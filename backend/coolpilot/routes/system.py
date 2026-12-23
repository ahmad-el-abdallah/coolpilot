"""This laptop: model, warranty, and the cheap status the bar widget and CLI poll."""
from __future__ import annotations

import platform
import re
import time

from flask import Blueprint, jsonify, request

from ..desktop import gpu_mode
from ..hw import fans, gpu, sensors, sysfs
from ..hw.device import cpu_model, device_name
from ..monitoring import blackbox, crash_diagnostics
from ..monitoring.conflicting_services import running_conflicts
from ..tuning import charge_limit, config_store, fan_mode, stability
from .json_api import error, json_body

bp = Blueprint("system", __name__)

DATE = re.compile(r"^\d{4}-\d{2}-\d{2}$")


@bp.get("/api/system")
def system_info():
    r = sysfs.read
    return jsonify({
        "device": device_name(),
        "model": r("sys/class/dmi/id/product_name"),
        "vendor": r("sys/class/dmi/id/sys_vendor"),
        "serial": r("sys/class/dmi/id/product_serial"),
        "bios": {"version": r("sys/class/dmi/id/bios_version"), "date": r("sys/class/dmi/id/bios_date")},
        "cpu": cpu_model(),
        "kernel": platform.release(),
        "hostname": platform.node(),
        "uptime_min": round(float((r("proc/uptime") or "0").split()[0]) / 60),
        "cpu_driver": r("sys/devices/system/cpu/cpu0/cpufreq/scaling_driver"),
        "governor": r("sys/devices/system/cpu/cpu0/cpufreq/scaling_governor"),
        "gpu_state": gpu.power_state(),
        "warranty": config_store.config().get("warranty"),
        "conflicts": running_conflicts(),
        "features": {"fan_curves": fans.available(), "diagnostics": crash_diagnostics.available(),
                     "gpu_mode_switch": gpu_mode.desktop_mode()["available"]},
    })


@bp.post("/api/system/warranty")
def set_warranty():
    """Warranty info the user copies from ASUS's checker (kept only on this machine)."""
    body = json_body()
    if body.get("clear"):
        config_store.update_config(warranty=None)
        return system_info()
    w = {}
    for k in ("start", "end"):
        v = str(body.get(k, "")).strip()
        if v and not DATE.match(v):
            return error(f"{k} must be a date like 2030-12-31")
        w[k] = v or None
    for k in ("territory", "note"):
        w[k] = str(body.get(k, "")).strip()[:120] or None
    if not w["end"]:
        return error("the warranty end date is required")
    config_store.update_config(warranty=w)
    return system_info()


_crash_cache: dict = {"at": 0.0, "value": None}


def _newest_crash() -> dict | None:
    """Most recent crash, cached for a minute (the bar asks every few seconds)."""
    if time.time() - _crash_cache["at"] > 60:
        crashes = blackbox.crash_events(limit=5)
        _crash_cache.update(at=time.time(), value=crashes[0] if crashes else None)
    return _crash_cache["value"]


@bp.get("/api/status")
def status():
    """Everything the bar needs, from sysfs only: never runs nvidia-smi, so polling
    it every few seconds doesn't keep a sleeping GPU awake."""
    cpu = next((d for d in map(sysfs.find_hwmon, sensors.CPU_TEMP_DRIVERS) if d), None)
    asus = sysfs.find_hwmon("asus")
    bat = sysfs.battery()
    last = blackbox.last_sample()
    newest = _newest_crash() if request.args.get("crash") else None
    seen = config_store.config().get("crash_seen")
    return jsonify({
        "device": device_name(),
        "profile": sysfs.read("sys/firmware/acpi/platform_profile"),
        "profiles": sysfs.SETTINGS["platform_profile"].choices() if sysfs.SETTINGS["platform_profile"].available() else [],
        "stability": stability.is_on(),
        "cpu_temp": sensors.read_milli(f"{cpu}/temp1_input") if cpu else None,
        "cpu_mhz": sensors.cpu_mhz()["avg"],
        "gpu_state": gpu.power_state(),
        "gpu_temp": last.get("gpu_temp") if last.get("gpu_state") not in (None, "suspended") else None,
        "fans": [sysfs.read_int(f"{asus}/fan{i}_input") for i in (1, 2)] if asus else [],
        "fan_mode": fan_mode.mode(),
        "battery": sysfs.read_int(f"{bat}/capacity") if bat else None,
        "ac": sysfs.on_ac(),
        "charge_limit": sysfs.SETTINGS["charge_limit"].get() if sysfs.SETTINGS["charge_limit"].available() else None,
        "full_once": charge_limit.full_once_active() is not None,
        "new_crash": bool(newest and newest["boot"] != seen and time.time() - newest["end"] < 7 * 86400),
    })
