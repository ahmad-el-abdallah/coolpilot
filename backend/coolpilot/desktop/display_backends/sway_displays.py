"""Sway: applied live with swaymsg, and kept in a marked block of ~/.config/sway/config.

Sway can't duplicate a display by itself. wl-mirror does it, if it's installed:
a full-screen window on the second display that shows the first one.
"""
from __future__ import annotations

import json
import os
import pwd
import re
import shutil

from .. import session, user_files
from . import DesktopSession, DisplayError, Traits

TRAITS = Traits("Sway")

BEGIN = "# BEGIN COOLPILOT DISPLAYS (managed by CoolPilot - edits only this block) #"
END = "# END COOLPILOT DISPLAYS #"
SYSTEM_CONFIG = "/etc/sway/config"

# Sway counts rotation clockwise, everything else here counterclockwise
ROTATION = {0: "normal", 1: "270", 2: "180", 3: "90"}
MIRROR_TAG = "coolpilot-mirror"


def _outputs(s: DesktopSession) -> list[dict]:
    try:
        return [o for o in json.loads(s.output(["swaymsg", "-t", "get_outputs", "-r"]) or "[]") if not o.get("non_desktop")]
    except ValueError:
        return []


def _mirrors(s: DesktopSession) -> dict[str, str]:
    """{copy: source} for the wl-mirror windows we started, from our own block."""
    block = re.search(re.escape(BEGIN) + r"(.*?)" + re.escape(END), _config_text(s)[1], re.DOTALL)
    return {c: src for c, src in re.findall(r"^exec .*wl-mirror .*--fullscreen-output (\S+) (\S+)$",
                                            block.group(1) if block else "", re.MULTILINE)}


def read(s: DesktopSession) -> list[dict]:
    mirrors = _mirrors(s)
    out = []
    for o in _outputs(s):
        modes = [f"{m['width']}x{m['height']}@{m['refresh'] / 1000:.2f}Hz" for m in o.get("modes") or []]
        now = o.get("current_mode") or {}
        turned = {"90": 3, "180": 2, "270": 1}.get(str(o.get("transform") or "normal").replace("flipped-", ""), 0)
        out.append({
            "name": o["name"], "description": " ".join(str(o.get(k) or "") for k in ("make", "model", "serial")).strip(),
            "make": o.get("make"), "model": o.get("model"),
            "width": now.get("width") or 0, "height": now.get("height") or 0,
            "refresh_rate": (now.get("refresh") or 0) / 1000 or None,
            "x": o["rect"]["x"], "y": o["rect"]["y"], "scale": o.get("scale") if (o.get("scale") or 0) > 0 else 1.0,
            "transform": turned, "focused": bool(o.get("focused")), "disabled": not o.get("active"),
            "mirror_of": mirrors.get(o["name"]) if o.get("active") else None, "available_modes": modes,
        })
    return out


def _config_text(s: DesktopSession) -> tuple[str, str]:
    path = os.path.join(session.home(s.uid) or "", ".config", "sway", "config")
    # without a config of their own the user gets the system's: start from that, or they'd lose every shortcut
    own = user_files.read(path, s.uid)
    if own is not None:
        return path, own
    try:
        with open(SYSTEM_CONFIG) as f:   # the system's own file: read as root
            return path, f.read()
    except OSError:
        return path, ""


def commands(layout: list[dict]) -> list[str]:
    out = []
    for m in layout:
        if not m["enabled"]:
            out.append(f"output {m['name']} disable")
            continue
        # a copy keeps a place of its own, past the others: two outputs on one spot confuse the mouse
        x, y = (m["x"], m["y"]) if not m["mirror_of"] else (30000, 30000)
        out.append(f"output {m['name']} enable mode {m['mode']} position {x} {y} scale {round(m['scale'], 6)} transform {ROTATION[m['transform']]}")
    return out


def _mirror_command(m: dict) -> list[str]:
    return ["wl-mirror", "--title", MIRROR_TAG, "--fullscreen-output", m["name"], m["mirror_of"]]


def apply(s: DesktopSession, layout: list[dict]) -> None:
    copies = [m for m in layout if m["mirror_of"]]
    if copies and not shutil.which("wl-mirror"):
        raise DisplayError("Sway needs the program wl-mirror to duplicate a display: install the package wl-mirror and try again")
    s.run(["pkill", "-u", str(s.uid), "-f", f"wl-mirror --title {MIRROR_TAG}"])
    # turn displays on before turning any off, so there is always one
    for c in sorted(commands(layout), key=lambda c: c.endswith("disable")):
        r = s.run(["swaymsg", c])
        if not r or r.returncode != 0:
            raise DisplayError(f"Sway refused it: {((r.stdout or r.stderr) if r else '').strip() or 'no answer'}")
    main = next((m["name"] for m in layout if m["primary"]), None)
    for m in copies:
        s.run(_mirror_command(m), wait=False)
    if main and not copies:
        s.run(["swaymsg", f"focus output {main}"])

    path, text = _config_text(s)
    body = "".join(c + "\n" for c in commands(layout)) + "".join("exec " + " ".join(_mirror_command(m)) + "\n" for m in copies)
    block = f"{BEGIN}\n{body}{END}\n"
    pattern = re.compile(re.escape(BEGIN) + r".*?" + re.escape(END) + r"\n?", re.DOTALL)
    try:
        if not pattern.search(text):
            if os.path.exists(path):
                user_files.back_up(path, s.uid)
            text += ("" if not text or text.endswith("\n") else "\n") + "\n" + block
        else:
            text = pattern.sub(lambda _: block, text)
        user_files.write(path, text, s.uid)
    except OSError as e:
        raise DisplayError(f"applied, but it couldn't be saved in {path} ({e.strerror or e})")
