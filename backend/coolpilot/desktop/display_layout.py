"""The arithmetic of a monitor arrangement: sizes, clean scales, and no holes between screens.

Pure functions on plain dicts, shared by every desktop in display_backends/.
A layout is a list of these, one per connected monitor:

    {"name", "enabled", "x", "y", "mode": "1920x1080@60.00", "scale", "transform", "primary", "mirror_of"}

Positions are in *scaled* pixels, as every Wayland desktop counts them: a
1920-pixel-wide screen at 125% is 1536 wide. Counting it as 1920 leaves a
384-pixel hole beside it, and the mouse can't cross a hole.
"""
from __future__ import annotations

import re

MODE_RE = re.compile(r"^(\d+)x(\d+)@([\d.]+)(?:Hz)?$")
INTERNAL_RE = re.compile(r"^(eDP|LVDS|DSI)", re.IGNORECASE)
STEPS = (1.0, 1.25, 1.5, 1.75, 2.0, 2.25, 2.5, 3.0, 3.5, 4.0)  # what Windows offers


class LayoutError(ValueError):
    pass


def is_internal(name: str) -> bool:
    return bool(INTERNAL_RE.match(name))


def parse_mode(mode: str) -> tuple[int, int, float]:
    m = MODE_RE.match(str(mode))
    try:
        return int(m.group(1)), int(m.group(2)), float(m.group(3))
    except (AttributeError, ValueError):
        raise LayoutError(f"invalid mode '{mode}'") from None


def closest_mode(modes: list[str], width: int, height: int, rate: float | None) -> str | None:
    """The offered mode with this size and the nearest refresh rate (rates are rounded differently everywhere)."""
    same = [(abs(r - (rate or 0)), m) for m in modes for w, h, r in [parse_mode(m)] if (w, h) == (width, height)]
    return min(same)[1] if same else None


def clean_scale(width: int, height: int, wanted: float) -> float | None:
    """The nearest scale that divides the screen into whole pixels, in Wayland's steps of 1/120.
    Compositors change or refuse any other, which would move the edges and open a hole."""
    near = [k for k in range(60, 601) if width * 120 % k == 0 and height * 120 % k == 0]
    best = min(near, key=lambda k: abs(k / 120 - wanted), default=None)
    return best / 120 if best and abs(best / 120 - wanted) <= 0.13 else None


def scales(width: int, height: int) -> list[float]:
    out: list[float] = []
    for step in STEPS:
        s = clean_scale(width, height, step)
        if s and s not in out and (s == 1 or min(width, height) / s >= 480):
            out.append(s)
    return out or [1.0]


def logical_size(item: dict, scaled: bool = True) -> tuple[int, int]:
    w, h, _ = parse_mode(item["mode"])
    if item.get("transform", 0) % 2:
        w, h = h, w
    s = item.get("scale") or 1.0
    return (round(w / s), round(h / s)) if scaled else (w, h)


# ------------------------------------------------------------------ closing holes and overlaps
Box = list  # [x, y, width, height]


def _overlap(a: Box, b: Box) -> tuple[int, int]:
    """How much two boxes share along x and along y; negative = the hole between them."""
    return (min(a[0] + a[2], b[0] + b[2]) - max(a[0], b[0]), min(a[1] + a[3], b[1] + b[3]) - max(a[1], b[1]))


def _shared(a: int, b: int) -> int:
    """How much of an edge has to touch for the mouse to find the way across."""
    return max(1, min(a, b) // 8)


def _collide(a: Box, b: Box) -> bool:
    ox, oy = _overlap(a, b)
    return ox > 0 and oy > 0


def _touch(a: Box, b: Box) -> bool:
    ox, oy = _overlap(a, b)
    return (ox == 0 and oy >= _shared(a[3], b[3])) or (oy == 0 and ox >= _shared(a[2], b[2]))


def _clamp(v: int, lo: int, hi: int) -> int:
    return max(lo, min(v, hi))


def _beside(box: Box, other: Box) -> list[tuple[int, int]]:
    """The four places next to `other`, each as close as possible to where `box` is now."""
    x, y, w, h = box
    ox, oy, ow, oh = other
    my, mx = _shared(h, oh), _shared(w, ow)
    yy, xx = _clamp(y, oy - h + my, oy + oh - my), _clamp(x, ox - w + mx, ox + ow - mx)
    return [(ox + ow, yy), (ox - w, yy), (xx, oy + oh), (xx, oy - h)]


def settle(boxes: dict[str, Box], anchor: str) -> dict[str, Box]:
    """Move screens as little as possible until all of them touch and none overlap, like Windows does.
    `anchor` stays where it is relative to the others; the result starts at 0,0."""
    placed = {anchor: list(boxes[anchor])}
    rest = {n: list(b) for n, b in boxes.items() if n != anchor}
    while rest:
        def fits(b: Box) -> bool:
            return any(_touch(b, p) for p in placed.values()) and not any(_collide(b, p) for p in placed.values())

        def distance(b: Box) -> int:
            return min(max(0, -ox) + max(0, -oy) for ox, oy in (_overlap(b, p) for p in placed.values()))
        name = next((n for n, b in rest.items() if fits(b)), None) or min(rest, key=lambda n: distance(rest[n]))
        box = rest.pop(name)
        if not fits(box):
            on_top = [p for p in placed.values() if _collide(box, p)
                      and 2 * _overlap(box, p)[0] * _overlap(box, p)[1] > box[2] * box[3]]
            if on_top:  # e.g. it was a mirror until now: to the right, not wherever is nearest
                box[0], box[1] = on_top[0][0] + on_top[0][2], on_top[0][1]
            spots = [s for p in placed.values() for s in _beside(box, p)]
            spots = [s for s in spots if not any(_collide([*s, box[2], box[3]], p) for p in placed.values())]
            if not fits(box):
                box[0], box[1] = min(spots, key=lambda s: (s[0] - box[0]) ** 2 + (s[1] - box[1]) ** 2)
        placed[name] = box
    left, top = min(b[0] for b in placed.values()), min(b[1] for b in placed.values())
    return {n: [b[0] - left, b[1] - top, b[2], b[3]] for n, b in placed.items()}


def tidy(layout: list[dict], scaled: bool = True) -> list[dict]:
    """The layout as it will really be applied: exactly one main display, positions without holes or overlaps."""
    layout = [dict(m) for m in layout]
    names = {m["name"] for m in layout}
    showing = {m["name"] for m in layout if m["enabled"] and not m["mirror_of"]}
    if not showing:
        raise LayoutError("at least one display has to stay on")
    for m in layout:
        if m["mirror_of"] and (m["mirror_of"] not in names or m["mirror_of"] not in showing):
            raise LayoutError(f"{m['name']} can't duplicate {m['mirror_of']}: that display isn't showing anything itself")
    main = next((m["name"] for m in layout if m["primary"] and m["name"] in showing), None) or min(
        showing, key=lambda n: (not is_internal(n), n))
    boxes = settle({m["name"]: [m["x"], m["y"], *logical_size(m, scaled)] for m in layout if m["name"] in showing}, main)
    for m in layout:
        m["primary"] = m["name"] == main
        source = m["mirror_of"] or m["name"]
        if source in boxes:
            m["x"], m["y"] = boxes[source][:2]
    return sorted(layout, key=lambda m: (not m["primary"], bool(m["mirror_of"]), m["x"], m["name"]))


def project(layout: list[dict], mode: str, name: str | None = None) -> list[dict]:
    """Windows' "Multiple displays" list (Win+P): the same layout, extended, duplicated or on one display only."""
    layout = [dict(m) for m in layout]
    if mode == "extend":
        for m in layout:
            m.update(enabled=True, mirror_of=None)
        return layout
    if mode == "duplicate":
        if len(layout) < 2:
            raise LayoutError("there is only one display connected")
        source = next((m["name"] for m in layout if m["primary"] and m["enabled"] and not m["mirror_of"]), layout[0]["name"])
        for m in layout:
            m.update(enabled=True, mirror_of=None if m["name"] == source else source)
        return layout
    if mode == "only":
        if name not in {m["name"] for m in layout}:
            raise LayoutError(f"unknown display '{name}'")
        for m in layout:
            m.update(enabled=m["name"] == name, mirror_of=None, primary=m["name"] == name)
        return layout
    raise LayoutError(f"unknown mode '{mode}'")


def with_common_modes(layout: list[dict], modes: dict[str, list[str]]) -> list[dict]:
    """For desktops that can only duplicate at one shared resolution: the largest that all copies have."""
    layout = [dict(m) for m in layout]
    for source in [m for m in layout if m["enabled"] and not m["mirror_of"]]:
        group = [source] + [m for m in layout if m["mirror_of"] == source["name"]]
        if len(group) == 1:
            continue
        shared = set.intersection(*({parse_mode(x)[:2] for x in modes[m["name"]]} for m in group))
        if not shared:
            raise LayoutError("these displays have no resolution in common, so they can't show the same picture")
        current = parse_mode(source["mode"])[:2]
        w, h = current if current in shared else max(shared, key=lambda s: s[0] * s[1])
        for m in group:
            if parse_mode(m["mode"])[:2] != (w, h):
                m["mode"] = max((x for x in modes[m["name"]] if parse_mode(x)[:2] == (w, h)), key=lambda x: parse_mode(x)[2])
            m["scale"], m["transform"] = source["scale"], source["transform"]
    return layout
