"""KDE Plasma, Wayland and X11, through its own kscreen-doctor. Plasma saves the arrangement itself."""
from __future__ import annotations

import json

from . import DesktopSession, DisplayError, Traits

TRAITS = Traits("KDE Plasma", remembers=True)

ROTATION = {0: "none", 1: "left", 2: "inverted", 3: "right"}
FROM_KDE = {1: 0, 2: 1, 4: 2, 8: 3}


def _outputs(s: DesktopSession) -> list[dict]:
    text = s.output(["kscreen-doctor", "-j"]) or ""
    try:
        data = json.loads(text[text.index("{"):])
    except ValueError:
        return []
    return [o for o in data.get("outputs", []) if o.get("connected")]


def _mode(m: dict) -> str:
    return f"{m['size']['width']}x{m['size']['height']}@{m['refreshRate']:.2f}Hz"


def read(s: DesktopSession) -> list[dict]:
    outputs = _outputs(s)
    names = {o["id"]: o["name"] for o in outputs}
    first = min((o.get("priority", 99) for o in outputs if o.get("enabled") and not o.get("replicationSource")), default=1)
    out = []
    for o in outputs:
        now = next((m for m in o["modes"] if m["id"] == o.get("currentModeId")), None)
        out.append({
            "name": o["name"], "description": " ".join(str(o.get(k) or "") for k in ("vendor", "model")).strip() or o["name"],
            "make": o.get("vendor"), "model": o.get("model"),
            "width": now["size"]["width"] if now else 0, "height": now["size"]["height"] if now else 0,
            "refresh_rate": now["refreshRate"] if now else None,
            "x": o["pos"]["x"], "y": o["pos"]["y"], "scale": o.get("scale") or 1.0,
            "transform": FROM_KDE.get(o.get("rotation"), 0), "focused": False, "disabled": not o.get("enabled"),
            "primary": bool(o.get("enabled")) and o.get("priority", 99) == first,
            "mirror_of": names.get(o.get("replicationSource")),
            "available_modes": list(dict.fromkeys(_mode(m) for m in o["modes"])),
        })
    return out


def apply(s: DesktopSession, layout: list[dict]) -> None:
    ids = {o["name"]: {_mode(m): m["id"] for m in reversed(o["modes"])} for o in _outputs(s)}
    args, priority = [], 1
    for m in layout:
        out = f"output.{m['name']}"
        if not m["enabled"]:
            args.append(f"{out}.disable")
            continue
        args += [f"{out}.enable", f"{out}.mode.{ids[m['name']][m['mode']]}", f"{out}.position.{m['x']},{m['y']}",
                 f"{out}.scale.{round(m['scale'], 6)}", f"{out}.rotation.{ROTATION[m['transform']]}",
                 f"{out}.mirror.{m['mirror_of'] or 'none'}", f"{out}.priority.{priority}"]
        priority += 1  # the layout starts with the main display, and copies come last
    r = s.run(["kscreen-doctor", *args])
    if not r or r.returncode != 0 or "failed" in r.stdout + r.stderr:  # it exits with 0 when Plasma says no
        raise DisplayError(f"Plasma refused it: {(r.stderr or r.stdout).strip() if r else 'no answer'}")
