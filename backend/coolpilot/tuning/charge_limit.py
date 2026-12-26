"""The battery charge limit: the user's own limit, put back at every boot, and
'charge to 100% once', which lifts the charge limit for one full charge, then puts
the normal limit back automatically.

The override lives in config (`charge_full_once`) so every path that re-applies
settings (boot, resume, charger plug/unplug, Stability mode) keeps 100% while it
is active - see profiles.resolve(). A watcher thread in the service ends it when
the battery is full, or after MAX_HOURS at the latest.
"""
from __future__ import annotations

import os
import threading
import time

from ..hw import sysfs
from . import config_store, profiles

MAX_HOURS = 24
CHECK_EVERY = float(os.environ.get("COOLPILOT_CHARGE_CHECK_INTERVAL", "30"))   # seconds between looks at the battery while "charge to 100% once" is on


class ChargeLimitError(ValueError):
    pass


def full_once_active() -> dict | None:
    o = config_store.config().get("charge_full_once")
    return o if isinstance(o, dict) else None


def _limit_setting():
    s = sysfs.SETTINGS["charge_limit"]
    if not s.available():
        raise ChargeLimitError("this laptop doesn't support a battery charge limit")
    return s


def _normal_limit(o: dict | None) -> int:
    """The limit to go back to: Stability mode's, if it manages the charge limit."""
    from . import stability
    if stability.is_on():
        item = stability.settings_config()["items"]["charge_limit"]
        if item["enabled"]:
            return int(item["value"])
    return int((o or {}).get("restore") or 100)


def start_full_once() -> dict:
    s = _limit_setting()
    o = full_once_active()
    if not o:
        o = {"since": time.time(), "until": time.time() + MAX_HOURS * 3600, "restore": s.get()}
    s.set(100)
    config_store.update_config(charge_full_once=o)
    return full_once_state()


def stop_full_once(reason: str = "cancelled", restore: bool = True) -> dict:
    o = full_once_active()
    if not o:
        return full_once_state()
    config_store.update_config(charge_full_once=None, charge_full_once_last={"reason": reason, "at": time.time()})
    if restore:
        try:
            _limit_setting().set(_normal_limit(o))
        except (ChargeLimitError, sysfs.SettingError):
            pass
    return full_once_state()


def enforce_boot_limit() -> dict:
    """Re-apply the charge limit the user last set directly (Battery & Display
    page) or via a profile - the same way fan mode and keyboard RGB "stick".
    Called unconditionally at boot/resume (profiles.apply_boot). An active
    "charge to 100% once" override, or Stability mode managing its own charge
    limit, both already take care of it and win here."""
    from . import stability
    try:
        s = _limit_setting()
    except ChargeLimitError:
        return {}
    if full_once_active():
        return {}
    if stability.is_on() and stability.settings_config()["items"]["charge_limit"]["enabled"]:
        return {}
    stored = config_store.config().get("charge_limit_boot")
    if stored is None:
        return {}
    try:
        value, _ = profiles.resolve("charge_limit", stored)
    except profiles.Skip:
        return {}
    try:
        s.set(value)
        return {"charge_limit": "ok"}
    except sysfs.SettingError as e:
        return {"charge_limit": str(e)}


def tick(now: float | None = None) -> str | None:
    """End the override when the battery is full or the time is up."""
    o = full_once_active()
    if not o:
        return None
    now = now or time.time()
    bat = sysfs.battery()
    pct = sysfs.read_int(f"{bat}/capacity") if bat else None
    status = sysfs.read(f"{bat}/status") if bat else None
    if pct is not None and (pct >= 100 or (pct >= 99 and status in ("Full", "Not charging"))):
        stop_full_once("full")
        return "full"
    if now >= o.get("until", 0):
        stop_full_once("timeout")
        return "timeout"
    return None


def full_once_state() -> dict:
    o = full_once_active()
    bat = sysfs.battery()
    try:
        available = _limit_setting() is not None
    except ChargeLimitError:
        available = False
    return {
        "available": available,
        "active": bool(o),
        "since": o.get("since") if o else None,
        "until": o.get("until") if o else None,
        "back_to": _normal_limit(o) if o else None,
        "percent": sysfs.read_int(f"{bat}/capacity") if bat else None,
        "last": config_store.config().get("charge_full_once_last"),
    }


_thread: threading.Thread | None = None
_stop = threading.Event()


def start_watcher() -> None:
    global _thread
    if _thread and _thread.is_alive():
        return

    def loop():
        while not _stop.wait(CHECK_EVERY):
            try:
                tick()
            except (OSError, ValueError):
                pass

    _thread = threading.Thread(target=loop, name="charge-once", daemon=True)
    _thread.start()
