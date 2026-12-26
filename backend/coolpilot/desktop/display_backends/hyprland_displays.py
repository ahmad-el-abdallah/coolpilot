"""Hyprland, with a Lua config (0.55 and later, Omarchy) or the older hyprland.conf.

The arrangement is written as a marked block in the user's config and Hyprland is
told to reload; if it then reports a new error, the old file comes back. Only the
block is ever touched.

Omarchy has a display panel and shortcuts of its own, which load after
monitors.lua and win. After applying here their saved choice for these monitors is
dropped, so whichever of the two was used last counts.
"""
from __future__ import annotations

import json
import os
import pwd
import re

from .. import hyprland, session, user_files
from . import DesktopSession, DisplayError, Traits

TRAITS = Traits("Hyprland")

BEGIN = "-- BEGIN COOLPILOT MONITORS (managed by CoolPilot - edits only this block) --"
END = "-- END COOLPILOT MONITORS --"
CONF_BEGIN = "# BEGIN COOLPILOT MONITORS (managed by CoolPilot - edits only this block) #"
CONF_END = "# END COOLPILOT MONITORS #"

# Omarchy's switches for "laptop screen off" and "mirror the laptop screen"
OMARCHY_SWITCHES = ("internal-monitor-disable.lua", "internal-monitor-mirror.lua")


def _hyprctl(s: DesktopSession, *args: str) -> str | None:
    r = hyprland.hyprctl(s.uid, s.rundir, list(args))
    return r.stdout if r and r.returncode == 0 else None


def read(s: DesktopSession) -> list[dict]:
    try:
        live = json.loads(_hyprctl(s, "-j", "monitors", "all") or "[]")
    except ValueError:
        return []
    if not isinstance(live, list):
        return []
    # mirrorOf is the *number* of the other monitor, not its name
    names = {str(m.get("id")): m.get("name") for m in live}
    out = []
    for m in live:
        mirror = m.get("mirrorOf")
        mirror = None if mirror in (None, "none", "") else names.get(str(mirror), mirror)
        if m.get("name") == "FALLBACK":  # Hyprland's stand-in when no real screen is on
            continue
        out.append({
            "name": m.get("name"), "description": m.get("description"),
            "make": m.get("make"), "model": m.get("model"),
            "width": m.get("width"), "height": m.get("height"), "refresh_rate": m.get("refreshRate"),
            "x": m.get("x"), "y": m.get("y"), "scale": m.get("scale", 1.0), "transform": m.get("transform", 0) % 4,
            "focused": bool(m.get("focused")), "disabled": bool(m.get("disabled")),
            "mirror_of": mirror, "available_modes": m.get("availableModes") or [],
        })
    return out


def _home(s: DesktopSession) -> str:
    return session.home(s.uid) or ""


def _read_text(path: str) -> str:
    try:
        with open(path) as f:
            return f.read()
    except OSError:
        return ""


def config_file(s: DesktopSession) -> tuple[str, bool]:
    """(the file to write the block in, whether it's Lua)."""
    folder = os.path.join(_home(s), ".config", "hypr")
    main = os.path.join(folder, "hyprland.lua")
    monitors = os.path.join(folder, "monitors.lua")
    if not os.path.exists(main) and os.path.exists(os.path.join(folder, "hyprland.conf")):
        return os.path.join(folder, "hyprland.conf"), False
    if os.path.exists(main) and not re.search(r"""^[^-\n]*(require|dofile).*monitors""", _read_text(main), re.MULTILINE):
        return main, True  # nothing loads monitors.lua here
    return monitors, True


def _hz(mode: str) -> str:
    return mode[:-2] if mode.endswith("Hz") else mode


def lua_lines(layout: list[dict]) -> str:
    lines = []
    for m in layout:
        if not m["enabled"]:
            # not `mode = "disable"` as in hyprland.conf: the Lua binding refuses that
            lines.append(f'hl.monitor({{ output = "{m["name"]}", disabled = true }})')
            continue
        # `disabled = false` has to be said: Hyprland remembers it from before otherwise
        extra = f', mirror = "{m["mirror_of"]}"' if m["mirror_of"] else ""
        lines.append(f'hl.monitor({{ output = "{m["name"]}", disabled = false, mode = "{_hz(m["mode"])}", '
                     f'position = "{m["x"]}x{m["y"]}", scale = {round(m["scale"], 6)}, transform = {m["transform"]}{extra} }})')
        if m["primary"]:
            lines.append(f'hl.config({{ cursor = {{ default_monitor = "{m["name"]}" }} }})')
    return "".join(line + "\n" for line in lines)


def conf_lines(layout: list[dict]) -> str:
    lines = []
    for m in layout:
        if not m["enabled"]:
            lines.append(f"monitor = {m['name']}, disable")
            continue
        extra = f", mirror, {m['mirror_of']}" if m["mirror_of"] else ""
        lines.append(f"monitor = {m['name']}, {_hz(m['mode'])}, {m['x']}x{m['y']}, {round(m['scale'], 6)}, "
                     f"transform, {m['transform']}{extra}")
        if m["primary"]:
            lines.append(f"cursor:default_monitor = {m['name']}")
    return "".join(line + "\n" for line in lines)


def _without_omarchys_choice(s: DesktopSession, live: list[dict]) -> dict[str, str | None]:
    """{file: new text, or None to delete it} so that Omarchy doesn't override the block."""
    state = os.path.join(_home(s), ".local", "state", "omarchy")
    changes: dict[str, str | None] = {
        p: None for p in (os.path.join(state, "toggles", "hypr", f) for f in OMARCHY_SWITCHES) if os.path.isfile(p)}
    settings = os.path.join(state, "monitors", "settings")
    text = _read_text(settings)
    if text:
        # each line ends with the monitor's identity: its name in the workspaces file, else its description
        ours = {str(m["description"]) for m in live} | {str(m["name"]) for m in live}
        for line in _read_text(os.path.join(state, "monitors", "workspaces")).splitlines():
            parts = line.split("\t")
            if len(parts) >= 3 and parts[1] in {m["name"] for m in live}:
                ours.add(parts[2])
        kept = "".join(line + "\n" for line in text.splitlines() if line.split("\t")[-1] not in ours)
        if kept != text:
            changes[settings] = kept
    return changes


def _write(path: str, text: str | None, uid: int) -> None:
    if text is None:
        try:
            os.remove(path)
        except FileNotFoundError:
            pass
    else:
        user_files.write(path, text, uid)


def apply(s: DesktopSession, layout: list[dict]) -> None:
    path, lua = config_file(s)
    begin, end = (BEGIN, END) if lua else (CONF_BEGIN, CONF_END)
    body = lua_lines(layout) if lua else conf_lines(layout)
    errors_before = (_hyprctl(s, "configerrors") or "").strip()
    text = _read_text(path)
    block = f"{begin}\n{body}{end}\n"
    pattern = re.compile(re.escape(begin) + r".*?" + re.escape(end) + r"\n?", re.DOTALL)
    first_time = not pattern.search(text)
    new_text = text + ("\n" if text and not text.endswith("\n") else "") + ("\n" if text else "") + block \
        if first_time else pattern.sub(lambda _: block, text)

    changes = {path: new_text, **(_without_omarchys_choice(s, read(s)) if lua else {})}
    before = {p: _read_text(p) if os.path.exists(p) else None for p in changes}
    try:
        if first_time and before[path] is not None:
            user_files.back_up(path, s.uid)  # the user's own file, once, before the first block goes in
        for p, t in changes.items():
            _write(p, t, s.uid)
    except OSError as e:
        raise DisplayError(f"couldn't write {os.path.basename(path)} ({e.strerror or e})")

    reloaded = _hyprctl(s, "reload") is not None
    errors = (_hyprctl(s, "configerrors") or "").strip() if reloaded else ""
    if not reloaded or (errors and errors != errors_before):
        for p, t in before.items():
            _write(p, t, s.uid)
        _hyprctl(s, "reload")
        raise DisplayError("that arrangement has a problem, so it wasn't applied - your previous "
                           f"{os.path.basename(path)} was restored ({errors or 'Hyprland did not reload'})")
