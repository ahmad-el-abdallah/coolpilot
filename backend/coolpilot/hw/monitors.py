"""Hyprland monitor arrangement: position, resolution, enable/disable, primary, mirror.

Hyprland-only (Omarchy) - unlike pointer.py there is no Sway/GNOME/KDE/X11 branch;
describe() reports {"available": False} the same way every other page in this app
degrades when its feature isn't supported here.

Two layers, mirroring pointer.py's hypr_input_lua()/set_hypr_input_lua():
  - live state: `hyprctl -j monitors all` (what's plugged in right now, including
    disabled/known-but-disconnected monitors, so a disabled one can be re-enabled).
  - persisted config: ~/.config/hypr/monitors.lua, a sequence of
    hl.monitor({ output=, mode=, position=, scale=, transform=[, mirror=] }) calls -
    the same native-Lua mechanism as input.lua (Hyprland reads it fresh on every
    start, so there is no boot/resume hook to wire up - unlike fan curves or the
    charge limit, nothing here resets on its own).

arrange() rewrites only CoolPilot's own marked block (never touching the user's
own lines, e.g. Omarchy's own wildcard `hl.monitor({ output = "", ... })` fallback
for any monitor CoolPilot has never configured), with the exact backup/reload/
configerrors-diff/rollback safety net set_hypr_input_lua() uses - this is what
makes it safe to ship despite real uncertainty about some field names (e.g.
whether `mirror = "<name>"` is accepted alongside mode/position/scale): a rejected
value gets caught and rolled back automatically rather than leaving a broken
monitors.lua in place.
"""
from __future__ import annotations

import glob
import json
import os
import pwd
import re
import shutil
import time

from ..desktop import run_as_user, sessions

MIN_SCALE, MAX_SCALE = 0.1, 5.0
MIN_TRANSFORM, MAX_TRANSFORM = 0, 3
NAME_RE = re.compile(r"^[A-Za-z0-9_.:-]+$")
MODE_RE = re.compile(r"^\d+x\d+@[\d.]+$")

BEGIN = "-- BEGIN COOLPILOT MONITORS (managed by CoolPilot - edits only this block) --"
END = "-- END COOLPILOT MONITORS --"


class MonitorError(ValueError):
    pass


def _signature(rundir: str) -> str | None:
    sigs = glob.glob(os.path.join(rundir, "hypr", "*"))
    return os.path.basename(sigs[0]) if sigs else None


def _session() -> tuple[int, str] | None:
    for uid, rundir in sessions():
        if _signature(rundir):
            return uid, rundir
    return None


def _hyprctl(uid: int, rundir: str, args: list[str]):
    sig = _signature(rundir)
    if not sig:
        return None
    return run_as_user(uid, rundir, ["hyprctl", *args], extra_env={"HYPRLAND_INSTANCE_SIGNATURE": sig})


def _path(uid: int) -> str:
    return os.path.join(pwd.getpwuid(uid).pw_dir, ".config", "hypr", "monitors.lua")


def _live(uid: int, rundir: str) -> list[dict]:
    r = _hyprctl(uid, rundir, ["-j", "monitors", "all"])
    if not r or r.returncode != 0:
        return []
    try:
        data = json.loads(r.stdout)
        return data if isinstance(data, list) else []
    except (ValueError, TypeError):
        return []


def describe() -> dict:
    found = _session()
    if not found:
        return {"available": False, "monitors": []}
    uid, rundir = found
    monitors = [{
        "name": m.get("name"), "description": m.get("description"),
        "width": m.get("width"), "height": m.get("height"), "refresh_rate": m.get("refreshRate"),
        "x": m.get("x"), "y": m.get("y"), "scale": m.get("scale", 1.0), "transform": m.get("transform", 0),
        "focused": bool(m.get("focused")), "disabled": bool(m.get("disabled")),
        "mirror_of": m.get("mirrorOf") if m.get("mirrorOf") not in (None, "none") else None,
        "available_modes": m.get("availableModes") or [],
    } for m in _live(uid, rundir)]
    return {"available": True, "monitors": monitors}


def _strip_mode(mode: str) -> str:
    return mode[:-2] if mode.endswith("Hz") else mode


def _monitor_line(m: dict, known: set[str]) -> str:
    name = m.get("name")
    if not isinstance(name, str) or not NAME_RE.match(name) or name not in known:
        raise MonitorError(f"unknown monitor '{name}'")
    if m.get("mirror_of"):
        mirror = m["mirror_of"]
        if not isinstance(mirror, str) or not NAME_RE.match(mirror) or mirror not in known:
            raise MonitorError(f"unknown monitor to mirror '{mirror}'")
        return f'hl.monitor({{ output = "{name}", mirror = "{mirror}" }})'
    if not m.get("enabled", True):
        # NOT `mode = "disable"` (classic .conf syntax) - the Lua binding rejects
        # that ("error applying field 'mode'"), confirmed live; it's its own field.
        return f'hl.monitor({{ output = "{name}", disabled = true }})'
    mode = _strip_mode(str(m.get("mode", "preferred")))
    if mode != "preferred" and not MODE_RE.match(mode):
        raise MonitorError(f"invalid mode for {name}")
    try:
        posx, posy = int(m["x"]), int(m["y"])
        scale = float(m.get("scale", 1.0))
    except (KeyError, TypeError, ValueError):
        raise MonitorError(f"invalid position/scale for {name}")
    if not (MIN_SCALE <= scale <= MAX_SCALE):
        raise MonitorError(f"scale out of range for {name}")
    transform = m.get("transform", 0)
    if not isinstance(transform, int) or not (MIN_TRANSFORM <= transform <= MAX_TRANSFORM):
        raise MonitorError(f"invalid transform for {name}")
    # `disabled = false` is required here, not just omitted - confirmed live
    # that Hyprland remembers a monitor's disabled state across calls that
    # don't mention the field at all, so re-enabling needs it explicit.
    return (f'hl.monitor({{ output = "{name}", disabled = false, mode = "{mode}", '
            f'position = "{posx}x{posy}", scale = {scale}, transform = {transform} }})')


def arrange(layout: list[dict]) -> dict:
    """Apply a whole arrangement atomically - one hyprctl reload for the entire
    drag-and-drop canvas, not one per box, so a multi-monitor rearrange is all-
    or-nothing, same as set_hypr_input_lua()."""
    found = _session()
    if not found:
        raise MonitorError("no Hyprland session found to apply this to")
    uid, rundir = found
    if not isinstance(layout, list) or not layout:
        raise MonitorError("at least one monitor is required")
    known = {m.get("name") for m in _live(uid, rundir)}

    primary = next((m.get("name") for m in layout if m.get("primary")), None)
    ordered = sorted(layout, key=lambda m: m.get("name") != primary)
    lines = [_monitor_line(m, known) for m in ordered]
    body = "".join(line + "\n" for line in lines)

    path = _path(uid)
    before = _hyprctl(uid, rundir, ["configerrors"])
    before_errors = before.stdout.strip() if before and before.returncode == 0 else ""

    try:
        with open(path) as f:
            text = f.read()
    except OSError:
        text = ""
    block = f"{BEGIN}\n{body}{END}\n"
    pattern = re.compile(re.escape(BEGIN) + r".*?" + re.escape(END) + r"\n?", re.DOTALL)
    new_text = pattern.sub(block, text) if pattern.search(text) else (
        text + ("\n" if text and not text.endswith("\n") else "") + ("\n" if text else "") + block)

    backup = None
    try:
        if os.path.exists(path):
            backup = f"{path}.bak.{int(time.time())}"
            shutil.copy2(path, backup)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w") as f:
            f.write(new_text)
    except OSError as e:
        raise MonitorError(f"couldn't write monitors.lua ({e.strerror or e})")

    r = _hyprctl(uid, rundir, ["reload"])
    after = _hyprctl(uid, rundir, ["configerrors"]) if r and r.returncode == 0 else None
    after_errors = after.stdout.strip() if after and after.returncode == 0 else ""
    new_errors = after_errors if after_errors and after_errors != before_errors else None

    if not r or r.returncode != 0 or new_errors:
        if backup:
            shutil.copy2(backup, path)
            _hyprctl(uid, rundir, ["reload"])
        detail = new_errors or "Hyprland didn't reload"
        raise MonitorError(f"that arrangement has a problem, so it wasn't applied - "
                           f"your previous monitors.lua was restored ({detail})")

    return describe()
