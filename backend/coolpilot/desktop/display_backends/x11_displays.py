"""Any X11 desktop without a display service of its own to ask (XFCE, Cinnamon, MATE, i3, ...), with xrandr.

X11 has no scale per monitor, and forgets the arrangement at logout: CoolPilot
puts it back (see monitors.restore).
"""
from __future__ import annotations

import re

from . import DesktopSession, DisplayError, Traits

TRAITS = Traits("X11", scaled=False, common_modes=True)

ROTATION = {0: "normal", 1: "left", 2: "inverted", 3: "right"}
OUTPUT = re.compile(r"^(\S+) connected( primary)?(?: (\d+)x(\d+)\+(-?\d+)\+(-?\d+))?(?: (left|inverted|right))?")
MODE = re.compile(r"^\s+(\d+)x(\d+)\s+(.*)$")


def read(s: DesktopSession) -> list[dict]:
    out: list[dict] = []
    current = None
    for line in (s.output(["xrandr", "--query"]) or "").splitlines():
        head = OUTPUT.match(line)
        if head:
            name, primary, w, _h, x, y, turned = head.groups()
            current = {
                "name": name, "description": name, "make": None, "model": None,
                "width": 0, "height": 0, "refresh_rate": None, "x": int(x or 0), "y": int(y or 0), "scale": 1.0,
                "transform": {"left": 1, "inverted": 2, "right": 3}.get(turned or "", 0),
                "focused": False, "disabled": w is None, "primary": bool(primary), "mirror_of": None,
                "available_modes": [], "scales": {},
            }
            out.append(current)
        elif line[:1].strip():
            current = None  # a disconnected output, or the "Screen 0" line
        elif current and MODE.match(line):
            mw, mh, rates = MODE.match(line).groups()
            for rate, mark in re.findall(r"(\d+\.\d+)(\*?)", rates):
                current["available_modes"].append(f"{mw}x{mh}@{rate}Hz")
                if mark:
                    current.update(width=int(mw), height=int(mh), refresh_rate=float(rate))
            current["scales"][f"{mw}x{mh}"] = [1.0]
    # two outputs on the same spot show the same picture
    shown = sorted((m for m in out if not m["disabled"]), key=lambda m: not m["primary"])
    for i, m in enumerate(shown):
        m["mirror_of"] = next((o["name"] for o in shown[:i] if (o["x"], o["y"]) == (m["x"], m["y"]) and not o["mirror_of"]), None)
    return out


def command(layout: list[dict]) -> list[str]:
    cmd = ["xrandr"]
    for m in layout:
        cmd += ["--output", m["name"]]
        if not m["enabled"]:
            cmd.append("--off")
            continue
        size, rate = m["mode"].replace("Hz", "").split("@")
        cmd += ["--mode", size, "--rate", rate, "--pos", f"{m['x']}x{m['y']}", "--rotate", ROTATION[m["transform"]]]
        if m["primary"]:
            cmd.append("--primary")
    return cmd


def apply(s: DesktopSession, layout: list[dict]) -> None:
    r = s.run(command(layout))
    if not r or r.returncode != 0:
        raise DisplayError(f"xrandr refused it: {r.stderr.strip() if r else 'no answer'}")
