"""Sensors, power and charge settings, fan curves and the keyboard backlight."""
from __future__ import annotations

from flask import Blueprint, jsonify

from ..hw import fans, keyboard_rgb, sensors, sysfs
from ..tuning import charge_limit, config_store, fan_mode, profiles
from .json_api import error, json_body

bp = Blueprint("hardware", __name__)


# ------------------------------------------------------------------ sensors and settings
@bp.get("/api/sensors")
def read_sensors():
    return jsonify(sensors.snapshot())


@bp.get("/api/settings")
def list_settings():
    return jsonify(sysfs.describe_all())


@bp.post("/api/settings/<key>")
def change_setting(key):
    body = json_body()
    if "value" not in body:
        return error("missing 'value'")
    try:
        if key == "charge_limit" and charge_limit.full_once_active():
            charge_limit.stop_full_once("manual", restore=False)  # a hand-picked limit ends "100% once"
        if key == "platform_profile":
            profiles.set_platform_profile(sysfs.SETTINGS[key].validate(body["value"]))
            fan_mode.enforce()  # the firmware just reloaded its own fan curves
            res = sysfs.SETTINGS[key].describe()
        else:
            res = sysfs.set_setting(key, body["value"])
            if key == "charge_limit":
                config_store.update_config(charge_limit_boot=res["value"])  # sticks, like the Fans page mode
    except sysfs.SettingError as e:
        return error(str(e))
    config_store.update_config(active_profile=None)
    return jsonify(res)


# ------------------------------------------------------------------ fans
@bp.get("/api/fans")
def read_fans():
    return jsonify({**fans.read_all(), **fan_mode.state()})


@bp.post("/api/fans/mode")
def set_fan_mode():
    try:
        results = fan_mode.set_mode(str(json_body().get("mode")))
    except ValueError as e:
        return error(str(e))
    return jsonify({**fans.read_all(), **fan_mode.state(), "results": results})


@bp.post("/api/fans/<int:fan>")
def edit_fan_curve(fan):
    body = json_body()
    try:
        if body.get("reset"):
            fans.reset(fan)
        elif "points" in body:
            fans.set_curve(fan, body["points"], enable=bool(body.get("custom", True)))
        elif "custom" in body:
            fans.set_mode(fan, bool(body["custom"]))
        else:
            return error("nothing to do")
    except fans.FanError as e:
        return error(str(e))
    fan_mode.remember_custom()  # hand edits become the "custom" fan mode and stick
    return jsonify({**fans.read_all(), **fan_mode.state()})


# ------------------------------------------------------------------ keyboard
@bp.get("/api/keyboard")
def keyboard_state():
    return jsonify(keyboard_rgb.state())


@bp.post("/api/keyboard")
def set_keyboard():
    body = json_body()
    try:
        rgb = tuple(int(c) for c in body.get("rgb", (255, 255, 255)))
        keyboard_rgb.set(str(body.get("mode")), rgb, int(body.get("speed", 0)))
    except (keyboard_rgb.KeyboardError, TypeError, ValueError) as e:
        return error(str(e))
    return jsonify(keyboard_rgb.state())
