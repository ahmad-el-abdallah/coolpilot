"""ASUS keyboard RGB (asus_wmi `kbd_rgb_mode`).

Brightness is already a plain Setting (sysfs.py's "kbd_backlight", 0..max_brightness).
This is the color/effect/speed side, which is a different, write-only kernel file:
writing "cmd mode red green blue speed" to kbd_rgb_mode sets it, but it can't be
read back (the attribute is 0600/-w------- by design - confirmed on this machine,
`cat` fails with EACCES even as root). So unlike every other setting here, CoolPilot
itself is the only source of truth for "what's currently set" - we persist the last
value we wrote and replay it on every boot/resume, the same way fan curves "stick"
via fan_mode.enforce().

The mode numbers below are community-reverse-engineered (this attribute has never
been officially documented) and come from the original asus-wmi RGB patch series -
they match this generation of the driver, but effect rendering can still vary by
model/firmware revision.
"""
from __future__ import annotations

from ..tuning import config_store
from . import sysfs

MODES = {"static": 0, "breathing": 1, "color_cycle": 2, "strobe": 3}


class KeyboardError(ValueError):
    pass


def _rgb_file() -> str | None:
    d = sysfs.kbd_backlight_dir()
    return f"{d}/kbd_rgb_mode" if d and sysfs.exists(f"{d}/kbd_rgb_mode") else None


def available() -> bool:
    return _rgb_file() is not None


def _validate(mode: str, rgb: tuple[int, int, int], speed: int) -> tuple[int, int, int, int]:
    if not isinstance(mode, str) or mode not in MODES:
        raise KeyboardError(f"mode must be one of {sorted(MODES)}")
    if len(rgb) != 3 or any(not isinstance(c, int) or not (0 <= c <= 255) for c in rgb):
        raise KeyboardError("rgb must be three integers 0-255")
    if not isinstance(speed, int) or not (0 <= speed <= 2):
        raise KeyboardError("speed must be 0, 1 or 2")
    return MODES[mode], *rgb, speed


def check_saved(saved) -> dict:
    """A saved keyboard state (from a backup), or KeyboardError."""
    if not isinstance(saved, dict) or not isinstance(saved.get("rgb"), list):
        raise KeyboardError("keyboard lighting is malformed")
    mode, rgb, speed = saved.get("mode"), saved["rgb"], saved.get("speed", 0)
    _validate(mode, rgb, speed)
    return {"mode": mode, "rgb": rgb, "speed": speed}


def set(mode: str, rgb: tuple[int, int, int], speed: int, *, _save: bool = True) -> None:
    if not available():
        raise KeyboardError("keyboard RGB isn't exposed by this kernel")
    mode_n, r, g, b, speed = _validate(mode, rgb, speed)
    try:
        sysfs.write(_rgb_file(), f"1 {mode_n} {r} {g} {b} {speed}")
    except OSError as e:
        raise KeyboardError(f"kbd_rgb_mode: write failed ({e.strerror or e})")
    if _save:
        config_store.update_config(keyboard_rgb={"mode": mode, "rgb": list(rgb), "speed": speed})


def state() -> dict:
    saved = config_store.config().get("keyboard_rgb") or {"mode": "static", "rgb": [255, 255, 255], "speed": 0}
    return {"available": available(), **saved}


def enforce() -> dict:
    """Re-apply the last saved RGB state (boot/resume) - belt-and-suspenders in
    case the firmware doesn't keep it across a reboot on its own."""
    if not available():
        return {}
    saved = config_store.config().get("keyboard_rgb")
    if not saved:
        return {}
    try:
        set(saved["mode"], tuple(saved["rgb"]), saved["speed"], _save=False)
        return {"keyboard_rgb": "ok"}
    except (KeyboardError, KeyError, TypeError) as e:
        return {"keyboard_rgb": f"error: {e}"}
