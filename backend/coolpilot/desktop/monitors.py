"""The Displays page: arrange, duplicate or switch off monitors, the way Windows' display settings work.

What a desktop needs is in display_backends/ (Hyprland, Sway, GNOME, KDE Plasma,
X11); the arithmetic is in display_layout.py. This module puts them together and
adds what Windows does around them:

  - a change is undone after CONFIRM_SECONDS unless the user keeps it, by a timer
    here and not in the page, because the page may be on the screen that went dark;
  - every set of connected monitors has its own remembered arrangement, put back
    when a monitor is plugged in or out;
  - if the only display that was on is unplugged, the others are switched on.
"""
from __future__ import annotations

import glob
import json
import os
import re
import sys
import threading
import time

from ..hw import sysfs
from ..tuning import config_store
from . import display_backends, display_layout, session
from .display_backends import DisplayError
from .display_layout import LayoutError



def _seconds(name: str, default: float) -> float:
    """COOLPILOT_DISPLAY_* replace the waits, for the tests (a real run never sets them)."""
    try:
        value = float(os.environ.get(name, ""))
    except ValueError:
        return default
    return value if value >= 0 else default


CONFIRM_SECONDS = _seconds("COOLPILOT_DISPLAY_CONFIRM_SECONDS", 15)
SETTLE_SECONDS = _seconds("COOLPILOT_DISPLAY_SETTLE_SECONDS", 4.0)   # how long a desktop gets to switch modes
WATCH_SECONDS = max(0.05, _seconds("COOLPILOT_DISPLAY_WATCH_INTERVAL", 3.0))
MAX_SAVED = 20
IDENTIFY_SECONDS = 3
MIN_SCALE, MAX_SCALE = 0.5, 5.0
NAME_RE = re.compile(r"^[A-Za-z0-9_.:-]+$")

_lock = threading.RLock()
_pending: dict | None = None  # {"undo": layout, "deadline": time, "timer": Timer}


class MonitorError(ValueError):
    pass


# ------------------------------------------------------------------ what is connected
def _found():
    found = display_backends.find()
    if not found:
        raise MonitorError("no desktop session found that CoolPilot can arrange displays on")
    return found


def _saved() -> dict:
    saved = config_store.config().get("displays")
    return saved if isinstance(saved, dict) else {}


def _set_key(monitors: list[dict]) -> str:
    return "|".join(sorted(f"{m['name']}={m['description'] or ''}" for m in monitors))


def _read(backend, s) -> list[dict]:
    """The connected monitors, with everything the desktops leave out filled in."""
    monitors = sorted((m for m in backend.read(s) if NAME_RE.match(str(m["name"]))),
                      key=lambda m: (not display_layout.is_internal(m["name"]), m["name"]))
    for number, m in enumerate(monitors, 1):
        m["number"], m["internal"] = number, display_layout.is_internal(m["name"])
        maker = " ".join(p for p in ((m.pop("make", None) or "").strip(), (m.pop("model", None) or "").strip()) if p)
        m["label"] = "Laptop screen" if m["internal"] else maker or m["description"] or m["name"]
        m["available_modes"] = [x for x in m["available_modes"] if display_layout.MODE_RE.match(x)]
        if not m["available_modes"] and m["width"]:  # a virtual display
            m["available_modes"] = [f"{m['width']}x{m['height']}@{m['refresh_rate'] or 60:.2f}Hz"]
        m["mode"] = display_layout.closest_mode(m["available_modes"], m["width"], m["height"], m["refresh_rate"]) \
            or (m["available_modes"] or [None])[0]
        sizes = dict.fromkeys(display_layout.parse_mode(x)[:2] for x in m["available_modes"])
        m.setdefault("scales", {f"{w}x{h}": display_layout.scales(w, h) for w, h in sizes})
    showing = [m for m in monitors if not m["disabled"] and not m["mirror_of"]]
    if showing and not any(m.get("primary") for m in showing):  # Hyprland and Sway have no main display
        main = next((m["name"] for m in _pending["applied"] if m["primary"]), None) if _pending else _saved().get("main")
        next((m for m in showing if m["name"] == main), showing[0])["primary"] = True
    for m in monitors:
        m["primary"] = bool(m.get("primary")) and m in showing
    return monitors


def _is_scaled(backend, monitors: list[dict]) -> bool:
    return monitors[0].get("scaled", backend.TRAITS.scaled) if monitors else True


def _layout(monitors: list[dict]) -> list[dict]:
    return [{"name": m["name"], "enabled": not m["disabled"], "x": m["x"], "y": m["y"], "mode": m["mode"],
             "scale": m["scale"], "transform": m["transform"], "primary": m["primary"], "mirror_of": m["mirror_of"]}
            for m in monitors]


def describe() -> dict:
    found = display_backends.find()
    if not found:
        return {"available": False, "monitors": []}
    backend, s = found
    monitors = _read(backend, s)
    pending = _pending
    return {"available": True, "desktop": backend.TRAITS.label, "scaled": _is_scaled(backend, monitors), "monitors": monitors,
            "confirm_seconds": max(0, round(pending["deadline"] - time.monotonic())) if pending else None}


# ------------------------------------------------------------------ changing it
def _checked(items, monitors: list[dict]) -> list[dict]:
    """A full layout from what the page sent: every field valid, whatever is missing taken from how it is now."""
    if not isinstance(items, list) or not items:
        raise MonitorError("at least one monitor is required")
    if not all(isinstance(m, dict) for m in items):
        raise MonitorError("each monitor must be an object")
    known = {m["name"]: m for m in monitors}
    layout = {m["name"]: m for m in _layout(monitors)}
    if any(m.get("primary") for m in items):
        for m in layout.values():
            m["primary"] = False
    for item in items:
        name = item.get("name")
        if not isinstance(name, str) or name not in known:
            raise MonitorError(f"unknown monitor '{name}'")
        m = layout[name]
        mirror = item.get("mirror_of", m["mirror_of"]) or None
        if mirror is not None and (mirror not in known or mirror == name):
            raise MonitorError(f"unknown monitor to mirror '{mirror}'")
        m.update(mirror_of=mirror, enabled=bool(item.get("enabled", m["enabled"] or mirror)), primary=bool(item.get("primary", m["primary"])))
        if not m["enabled"]:
            m["mirror_of"] = None
        mode = item.get("mode")
        if mode not in (None, "preferred"):
            try:
                asked = display_layout.parse_mode(mode)
                m["mode"] = display_layout.closest_mode(known[name]["available_modes"] or [mode], *asked)
            except LayoutError as e:
                raise MonitorError(f"{name}: {e}")
        if m["enabled"] and not m["mode"]:
            raise MonitorError(f"{name} doesn't offer that resolution")
        try:
            m["x"], m["y"] = int(item.get("x", m["x"])), int(item.get("y", m["y"]))
            scale = float(item.get("scale", m["scale"]))
        except (TypeError, ValueError, OverflowError):
            raise MonitorError(f"invalid position/scale for {name}")
        if not MIN_SCALE <= scale <= MAX_SCALE:
            raise MonitorError(f"scale out of range for {name}")
        if m["mode"]:
            w, h, _ = display_layout.parse_mode(m["mode"])
            offered = known[name]["scales"].get(f"{w}x{h}") or [1.0]
            # keep an unusual scale the user set elsewhere, as long as it gives whole pixels
            m["scale"] = display_layout.clean_scale(w, h, scale) if scale not in offered and scale == known[name]["scale"] else None
            m["scale"] = m["scale"] or min(offered, key=lambda v: abs(v - scale))
        transform = item.get("transform", m["transform"])
        if isinstance(transform, bool) or not isinstance(transform, int) or not 0 <= transform <= 3:
            raise MonitorError(f"invalid transform for {name}")
        m["transform"] = transform
    return list(layout.values())


def _same(a: list[dict], b: list[dict], positions: bool = True) -> bool:
    def how(m: dict) -> tuple:
        if not m["enabled"]:
            return ("off",)
        if m["mirror_of"]:
            return ("copy", m["mirror_of"])
        w, h, rate = display_layout.parse_mode(m["mode"])
        place = (m["x"], m["y"]) if positions else ()
        return (w, h, round(rate), round(m["scale"], 2), m["transform"], *place)
    return {m["name"]: how(m) for m in a} == {m["name"]: how(m) for m in b}


def _apply(backend, s, layout: list[dict], monitors: list[dict]) -> list[dict]:
    """Tidy the layout, apply it, and return what was applied."""
    try:
        if backend.TRAITS.common_modes:
            layout = display_layout.with_common_modes(layout, {m["name"]: m["available_modes"] for m in monitors})
        layout = display_layout.tidy(layout, _is_scaled(backend, monitors))
        backend.apply(s, layout)
    except (LayoutError, DisplayError) as e:
        raise MonitorError(str(e)) from e
    return layout


def _took_effect(backend, s, layout: list[dict]) -> bool:
    deadline = time.monotonic() + SETTLE_SECONDS
    while True:
        if _same(_layout(_read(backend, s)), layout, positions=False):
            return True
        if time.monotonic() > deadline:
            return False
        time.sleep(0.2)


def _is_extended(layout: list[dict]) -> bool:
    return len(layout) > 1 and all(m["enabled"] and not m["mirror_of"] for m in layout)


def _remember(layout: list[dict], monitors: list[dict], before: list[dict]) -> None:
    """Save the layout for this set of monitors, and the last extended one, for going back to "Extend"."""
    saved, key = _saved(), _set_key(monitors)

    def with_this(name: str, value: list[dict] | None) -> dict:
        kept = {k: v for k, v in (saved.get(name) or {}).items() if k != key or value is None}
        if value is not None:
            kept[key] = value
        return dict(list(kept.items())[-MAX_SAVED:])
    extended = next((x for x in (layout, before) if _is_extended(x)), None)
    main = next((m["name"] for m in layout if m["primary"]), None)
    config_store.update_config(displays={"main": main, "layouts": with_this("layouts", layout),
                                         "extended": with_this("extended", extended)})


def _change(make, confirm: bool) -> dict:
    """Apply make(monitors) -> layout. With `confirm`, it's undone again unless keep() is called in time."""
    global _pending
    with _lock:
        backend, s = _found()
        monitors = _read(backend, s)
        if not monitors:
            raise MonitorError(f"{backend.TRAITS.label} didn't say which displays are connected")
        before = _layout(monitors)
        try:
            layout = make(monitors)
        except LayoutError as e:
            raise MonitorError(str(e)) from e
        undo = _pending["undo"] if _pending else before  # a second change within the 15 s: back to the last kept one
        _forget_pending()
        try:
            applied = _apply(backend, s, layout, monitors)
        except MonitorError:
            if not _same(_layout(_read(backend, s)), before):  # refused halfway through
                _apply(backend, s, before, monitors)
            raise
        if not _took_effect(backend, s, applied):
            _apply(backend, s, before, monitors)
            raise MonitorError(f"{backend.TRAITS.label} didn't switch to that, so the previous setup was put back")
        if confirm and not backend.TRAITS.confirms:
            timer = threading.Timer(CONFIRM_SECONDS, _time_is_up)
            timer.daemon = True
            _pending = {"undo": undo, "applied": applied, "deadline": time.monotonic() + CONFIRM_SECONDS, "timer": timer}
            timer.start()
        else:
            _remember(applied, monitors, before)
        return describe()


def arrange(layout: list[dict], confirm: bool = False) -> dict:
    return _change(lambda monitors: _checked(layout, monitors), confirm)


def _beside_main(layout: list[dict]) -> list[dict]:
    """Displays that show nothing of their own have no place worth keeping: tidy() puts them to the right of the main one."""
    main = next((m for m in layout if m["primary"]), layout[0])
    return [m if m["enabled"] and not m["mirror_of"] else {**m, "x": main["x"], "y": main["y"]} for m in layout]


def project(mode: str, name: str | None = None, confirm: bool = False) -> dict:
    """extend | duplicate | only (with the display's name, or "internal" / "external")."""
    def make(monitors):
        target = name
        if mode == "extend" and not _is_extended(_layout(monitors)):
            before = (_saved().get("extended") or {}).get(_set_key(monitors))
            try:
                if before:
                    return _checked(before, monitors)  # where the screens were before duplicating or switching one off
            except MonitorError:
                pass  # from another version, or a mode the monitor no longer has
            return display_layout.project(_beside_main(_layout(monitors)), mode)
        if name in ("internal", "external"):
            target = next((m["name"] for m in monitors if m["internal"] == (name == "internal")), None)
            if not target:
                raise MonitorError("there is no laptop screen" if name == "internal" else "no external display is connected")
        return display_layout.project(_layout(monitors), mode, target)
    return _change(make, confirm)


def _forget_pending() -> dict | None:
    global _pending
    was, _pending = _pending, None
    if was:
        was["timer"].cancel()
    return was


def keep() -> dict:
    with _lock:
        was = _forget_pending()
        if was:
            backend, s = _found()
            _remember(was["applied"], _read(backend, s), was["undo"])
        return describe()


def revert() -> dict:
    with _lock:
        was = _forget_pending()
        if was:
            backend, s = _found()
            monitors = _read(backend, s)
            connected = {m["name"] for m in monitors}
            if {m["name"] for m in was["undo"]} == connected:
                _apply(backend, s, was["undo"], monitors)
                _took_effect(backend, s, was["undo"])
        return describe()


def _time_is_up() -> None:
    try:
        with _lock:
            # keep() or a newer change may have won the lock just before
            if _pending and _pending["deadline"] <= time.monotonic() + 0.5:
                revert()
    except MonitorError as e:
        print(f"displays: couldn't undo the change ({e})", file=sys.stderr)


# ------------------------------------------------------------------ plugging in and out
def restore(rescue_only: bool = False) -> bool:
    """Put back the arrangement remembered for the monitors connected now. True if anything was changed.
    Without one, only make sure that at least one display is on."""
    with _lock:
        found = display_backends.find()
        if not found or found[0].TRAITS.remembers or _pending:
            return False
        backend, s = found
        monitors = _read(backend, s)
        if not monitors:
            return False
        now = _layout(monitors)
        dark = not any(m["enabled"] and not m["mirror_of"] for m in now)
        saved = (_saved().get("layouts") or {}).get(_set_key(monitors))
        if saved and not (rescue_only and not dark):
            try:
                layout = display_layout.tidy(_checked(saved, monitors), _is_scaled(backend, monitors))
            except ValueError:  # saved by another version, or the monitor's modes changed
                layout = None
            if layout and not _same(layout, now):
                _apply(backend, s, layout, monitors)
                return True
            if layout:
                return False
        if dark:
            _apply(backend, s, display_layout.project(_beside_main(now), "extend"), monitors)
            return True
        return False


def _connected() -> tuple:
    """Which connectors have a monitor, and which desktops are running. Cheap: a few small files, no programs."""
    plugged = []
    for path in sorted(glob.glob(os.path.join(sysfs.ROOT, "sys/class/drm/card*-*/status"))):
        try:
            with open(path) as f:
                if f.read().strip() == "connected":
                    plugged.append(path)
        except OSError:
            continue
    desktops = [p for _uid, rundir in session.sessions() for name in ("hypr/*", "sway-ipc.*.sock")
                for p in sorted(glob.glob(os.path.join(rundir, name)))]
    return tuple(plugged), tuple(desktops + sorted(glob.glob("/tmp/.X11-unix/X*")))


def _watch() -> None:
    done = seen = None
    while True:
        try:
            now = _connected()
            if now != done and now == seen:  # the same twice: a monitor that's being plugged in has settled
                restore(rescue_only=done is None)  # when only the service started, leave a working setup alone
                done = now
            seen = now
        except Exception as e:  # a watcher must survive whatever a half-started desktop answers
            print(f"displays: {e}", file=sys.stderr)
            done = seen
        time.sleep(WATCH_SECONDS)


def start_watcher() -> None:
    threading.Thread(target=_watch, name="displays", daemon=True).start()


# ------------------------------------------------------------------ "Identify"
def identify() -> dict:
    """Show each display's number on it for a moment."""
    backend, s = _found()
    monitors = _read(backend, s)
    signs = []
    for m in monitors:
        if m["disabled"] or m["mirror_of"]:
            continue
        numbers = [m["number"]] + [c["number"] for c in monitors if c["mirror_of"] == m["name"]]
        signs.append({"name": m["name"], "x": m["x"], "y": m["y"], "text": " | ".join(map(str, sorted(numbers)))})
    if not os.path.exists("/usr/bin/python3"):
        raise MonitorError("the numbers need the system's Python with GTK 3")
    script = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "identify_window.py")
    if not (s.env.get("WAYLAND_DISPLAY") or s.env.get("DISPLAY")):
        env = session.process_env(s.uid, None, having="WAYLAND_DISPLAY") or session.process_env(s.uid, None, having="DISPLAY") or {}
        s.env.update({k: env[k] for k in ("WAYLAND_DISPLAY", "DISPLAY", "XAUTHORITY") if env.get(k)})
    check = s.run(["/usr/bin/python3", "-I", script, "--check"])
    if not check or check.returncode != 0:
        raise MonitorError("the numbers need GTK 3 for Python - ./install.sh --check prints how to install it")
    s.run(["/usr/bin/python3", "-I", script, json.dumps(signs), str(IDENTIFY_SECONDS)], wait=False)
    return {"shown": len(signs)}
