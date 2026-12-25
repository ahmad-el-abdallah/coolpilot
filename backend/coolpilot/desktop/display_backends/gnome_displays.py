"""GNOME, Wayland and X11, through the D-Bus interface that GNOME Settings uses.

GNOME saves the arrangement per set of monitors, and asks "Keep these display
settings?" by itself.
"""
from __future__ import annotations

import ast
import re

from . import DesktopSession, DisplayError, Traits

TRAITS = Traits("GNOME", remembers=True, confirms=True, common_modes=True)

DEST = ["--session", "--dest", "org.gnome.Mutter.DisplayConfig", "--object-path", "/org/gnome/Mutter/DisplayConfig"]
SAVE = 2  # 1 = until logout, 2 = saved, after GNOME has asked the user

TOKEN = re.compile(r"""('(?:[^'\\]|\\.)*'|"(?:[^"\\]|\\.)*")|\b(?:byte|u?int(?:16|32|64)|double|objectpath|signature|handle)\s+"""
                   r"""|@[a-z(){}]+\s+|[<>]|\btrue\b|\bfalse\b""")


def parse(text: str):
    """What gdbus prints (GVariant text), as Python values."""
    words = {"true": "True", "false": "False"}
    return ast.literal_eval(TOKEN.sub(lambda m: m.group(1) or words.get(m.group(0), ""), text).strip())


def _state(s: DesktopSession):
    text = s.output(["gdbus", "call", *DEST, "--method", "org.gnome.Mutter.DisplayConfig.GetCurrentState"])
    if not text:
        return None
    try:
        return parse(text)
    except (ValueError, SyntaxError):
        return None


def _scaled(props: dict) -> bool:
    return props.get("layout-mode", 1) == 1  # 2: positions count real pixels, on X11 and without fractional scaling


def _mode(m) -> str:
    return f"{m[1]}x{m[2]}@{m[3]:.2f}Hz"


def _modes(monitor) -> dict[str, tuple]:
    out: dict[str, tuple] = {}
    for m in monitor[1]:
        if m[6].get("is-interlaced") or m[6].get("refresh-rate-mode") == "variable":
            continue
        out.setdefault(_mode(m), m)
    return out


def read(s: DesktopSession) -> list[dict]:
    state = _state(s)
    if not state:
        return []
    _serial, monitors, logical, props = state
    out = []
    for mon in monitors:
        (name, vendor, product, serial), modes, mprops = mon
        place = next((lm for lm in logical if any(spec[0] == name for spec in lm[5])), None)
        now = next((m for m in modes if m[6].get("is-current")), None)
        first = place[5][0][0] if place else None
        by_size: dict[str, list[float]] = {}
        for m in modes:
            by_size.setdefault(f"{m[1]}x{m[2]}", sorted(m[5]) or [1.0])
        out.append({
            "name": name, "description": mprops.get("display-name") or f"{vendor} {product}".strip(),
            "make": vendor, "model": product, "serial": serial,
            "width": now[1] if now else 0, "height": now[2] if now else 0, "refresh_rate": now[3] if now else None,
            "x": place[0] if place else 0, "y": place[1] if place else 0, "scale": place[2] if place else 1.0,
            "transform": place[3] % 4 if place else 0, "focused": False, "disabled": place is None,
            "primary": bool(place and place[4] and first == name),
            "mirror_of": first if place and first != name else None,
            "available_modes": list(_modes(mon)), "scales": by_size, "scaled": _scaled(props),
        })
    return out


def apply(s: DesktopSession, layout: list[dict]) -> None:
    state = _state(s)
    if not state:
        raise DisplayError("GNOME didn't answer")
    serial, monitors, _logical, _props = state
    modes = {mon[0][0]: _modes(mon) for mon in monitors}
    logical = []
    for m in layout:
        if not m["enabled"] or m["mirror_of"]:
            continue
        group = [m] + [c for c in layout if c["mirror_of"] == m["name"]]
        # GNOME only takes the exact scales it offers for a mode
        offered = modes[m["name"]][m["mode"]][5] or [1.0]
        scale = min(offered, key=lambda v: abs(v - m["scale"]))
        copies = ", ".join(f"('{c['name']}', '{modes[c['name']][c['mode']][0]}', @a{{sv}} {{}})" for c in group)
        logical.append(f"({m['x']}, {m['y']}, {scale!r}, uint32 {m['transform']}, {'true' if m['primary'] else 'false'}, [{copies}])")
    r = s.run(["gdbus", "call", *DEST, "--method", "org.gnome.Mutter.DisplayConfig.ApplyMonitorsConfig",
               f"uint32 {serial}", f"uint32 {SAVE}", f"[{', '.join(logical)}]", "@a{sv} {}"])
    if not r or r.returncode != 0:
        raise DisplayError(f"GNOME refused it: {r.stderr.strip().split(': ')[-1] if r else 'no answer'}")
