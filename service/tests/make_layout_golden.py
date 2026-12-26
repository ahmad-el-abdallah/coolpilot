#!/usr/bin/env python3
"""Makes service/tests/golden/layout.json: what Python's display_layout.py answers for many inputs, for the C++ port to equal (tests/layout_test.cpp).

    python3 service/tests/make_layout_golden.py

The Python file is the reference. Inputs are seeded, so running this again gives the same file. Cases where Python's answer depends on
set order (two modes with the same area, two rates that tie) are left out on purpose: the C++ port keeps lists in order and doesn't promise Python's set order.
"""
import json
import os
import random
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "backend"))
from coolpilot.desktop import display_layout as dl  # noqa: E402

rng = random.Random(20261226)
SIZES = [(1920, 1080), (2560, 1440), (3840, 2160), (1366, 768), (2880, 1800), (1600, 900), (1280, 720)]   # no two with the same area
NAMES = ["eDP-1", "HDMI-A-1", "DP-1", "DP-2", "DP-3", "LVDS-1"]
SCALES = [1.0, 1.0, 1.25, 1.5, 1.6, 1.75, 2.0, 2.5, 3.0]


def call(fn, *args):
    try:
        return {"value": fn(*args)}
    except dl.LayoutError as e:
        return {"error": str(e)}


def mode_string(w, h, rate, hz):
    return f"{w}x{h}@{rate:.2f}" + ("Hz" if hz else "")


def random_layout(count=None):
    count = count or rng.randint(1, 4)
    names = rng.sample(NAMES, count)
    layout = []
    for n in names:
        w, h = rng.choice(SIZES)
        layout.append({"name": n, "enabled": rng.random() < 0.85, "x": rng.choice([0, 0, 1920, 1536, 2560, -1280, 500, 3000, 1080]),
                       "y": rng.choice([0, 0, 0, 100, -300, 1080, 720]), "mode": mode_string(w, h, rng.choice([59.94, 60.0, 144.0, 120.0]), rng.random() < 0.5),
                       "scale": rng.choice(SCALES), "transform": rng.choice([0, 0, 0, 1, 2, 3]), "primary": False, "mirror_of": None})
    if rng.random() < 0.7:
        rng.choice(layout)["primary"] = True
    for m in layout:   # some copies
        if len(layout) > 1 and rng.random() < 0.25:
            m["mirror_of"] = rng.choice([o["name"] for o in layout if o is not m])
            if rng.random() < 0.5:
                m["x"], m["y"] = 0, 0
    return layout


def fix_boxes(layout):
    """Positions as the page would send them (the tidy cases also want ones that overlap or leave holes, which random ones do)."""
    return layout


cases = {}

# ---- parse_mode, closest_mode, clean_scale, scales, logical_size
modes = ["1920x1080@60.00", "1920x1080@60.00Hz", "2560x1440@144", "3840x2160@59.94Hz", "1366x768@60.", "x", "", "1920x1080", "1920x1080@", "1920x1080@6.0.0",
         "1920x1080@60Hzz", "0x0@0", "12345678x2@1", "1920X1080@60"]
cases["parse_mode"] = [{"in": m, "out": call(lambda s: list(dl.parse_mode(s)), m)} for m in modes]
offered = ["1920x1080@60.00Hz", "1920x1080@144.00Hz", "1920x1080@59.94Hz", "1280x720@60.00Hz", "2560x1440@165.00Hz"]
cases["closest_mode"] = [{"modes": offered, "w": w, "h": h, "rate": r, "out": call(dl.closest_mode, offered, w, h, r)}
                         for (w, h) in [(1920, 1080), (1280, 720), (2560, 1440), (800, 600)] for r in (None, 60.0, 59.9, 100.0, 144.0, 200.0)]
cases["closest_mode"].append({"modes": ["1x1@x"], "w": 1, "h": 1, "rate": 1.0, "out": call(dl.closest_mode, ["1x1@x"], 1, 1, 1.0)})
cases["clean_scale"] = [{"w": w, "h": h, "wanted": s, "out": dl.clean_scale(w, h, s)}
                        for (w, h) in SIZES + [(1920, 1200), (3440, 1440), (5120, 2880), (800, 600)] for s in (0.5, 1.0, 1.1, 1.25, 1.5, 1.6, 1.75, 2.0, 2.25, 2.5, 3.0, 4.0, 5.0)]
cases["scales"] = [{"w": w, "h": h, "out": dl.scales(w, h)} for (w, h) in SIZES + [(1920, 1200), (3440, 1440), (5120, 2880), (800, 600), (640, 480)]]
cases["logical_size"] = []
for _ in range(60):
    w, h = rng.choice(SIZES)
    item = {"mode": mode_string(w, h, 60, rng.random() < 0.5), "scale": rng.choice(SCALES + [1.3333333, 1.6667, 0.75]), "transform": rng.choice([0, 1, 2, 3])}
    cases["logical_size"].append({"item": item, "scaled": rng.random() < 0.7, "out": list(dl.logical_size(item, rng.random() < 0.0 or True))})
    cases["logical_size"][-1]["scaled"] = True
    cases["logical_size"].append({"item": item, "scaled": False, "out": list(dl.logical_size(item, False))})

# ---- settle: boxes in order
cases["settle"] = []
for _ in range(160):
    count = rng.randint(1, 4)
    names = rng.sample(NAMES, count)
    boxes = {n: [rng.choice([0, 0, 960, 1536, 1920, 2560, -800, 400, 3000]), rng.choice([0, 0, 100, -300, 1080, 720, 900]),
                 *rng.choice([(1920, 1080), (1536, 864), (2560, 1440), (1280, 720), (1920, 1200), (1098, 686)])] for n in names}
    anchor = rng.choice(names)
    try:
        out = dl.settle({k: list(v) for k, v in boxes.items()}, anchor)
    except (ValueError, KeyError, IndexError):
        continue   # Python itself fails here (no spot at all): nothing to equal
    cases["settle"].append({"boxes": [[k, v] for k, v in boxes.items()], "anchor": anchor, "out": [[k, v] for k, v in out.items()]})

# ---- tidy, project, with_common_modes
cases["tidy"] = []
for _ in range(260):
    layout = random_layout()
    scaled = rng.random() < 0.8
    try:
        got = call(dl.tidy, [dict(m) for m in layout], scaled)
    except (ValueError, KeyError, IndexError):
        continue
    cases["tidy"].append({"layout": layout, "scaled": scaled, "out": got})

cases["project"] = []
for _ in range(140):
    layout = random_layout()
    mode = rng.choice(["extend", "duplicate", "only", "only", "mirror", "", "Extend"])
    name = rng.choice([None, layout[0]["name"], layout[-1]["name"], "nope"])
    cases["project"].append({"layout": layout, "mode": mode, "name": name, "out": call(dl.project, [dict(m) for m in layout], mode, name)})

cases["with_common_modes"] = []
RATES = [60.0, 59.94, 144.0, 120.0, 75.0, 165.0]
for _ in range(140):
    layout = random_layout(rng.randint(2, 4))
    offers = {}
    for m in layout:
        picks = rng.sample(SIZES, rng.randint(1, len(SIZES)))
        offers[m["name"]] = [mode_string(w, h, r, rng.random() < 0.5) for (w, h) in picks for r in rng.sample(RATES, rng.randint(1, 3))]
        if rng.random() < 0.7:   # the mode it runs at is one it offers
            offers[m["name"]].append(m["mode"])
    out = call(dl.with_common_modes, [dict(m) for m in layout], {k: list(v) for k, v in offers.items()})
    cases["with_common_modes"].append({"layout": layout, "modes": [[k, v] for k, v in offers.items()], "out": out})

path = os.path.join(HERE, "golden", "layout.json")
os.makedirs(os.path.dirname(path), exist_ok=True)
with open(path, "w") as f:
    json.dump(cases, f, indent=None, separators=(",", ":"), sort_keys=False)
    f.write("\n")
print({k: len(v) for k, v in cases.items()}, "->", path, os.path.getsize(path), "bytes")
