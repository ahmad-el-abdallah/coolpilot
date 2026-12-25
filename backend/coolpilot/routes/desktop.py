"""The desktop session: pointer speed, monitors, workspaces, night light and which GPU draws the desktop."""
from __future__ import annotations

from flask import Blueprint, jsonify

from ..desktop import gpu_mode, monitors, night_light, pointer, workspaces
from .json_api import error, json_body

bp = Blueprint("desktop", __name__)


# ------------------------------------------------------------------ pointer
@bp.get("/api/pointer")
def pointer_settings():
    return jsonify(pointer.describe())


@bp.get("/api/pointer/input-lua")
def read_input_lua():
    return jsonify(pointer.hypr_input_lua())


@bp.post("/api/pointer/input-lua")
def save_input_lua():
    body = json_body()
    try:
        return jsonify(pointer.set_hypr_input_lua(str(body.get("content", ""))))
    except pointer.PointerError as e:
        return error(str(e))


@bp.post("/api/pointer/<kind>")
def set_pointer(kind):
    body = json_body()
    if "value" not in body:
        return error("missing 'value'")
    try:
        return jsonify(pointer.set(kind, float(body["value"])))
    except (pointer.PointerError, TypeError, ValueError) as e:
        return error(str(e))


# ------------------------------------------------------------------ GPU mode
@bp.get("/api/gpu/desktop-mode")
def gpu_desktop_mode():
    return jsonify(gpu_mode.desktop_mode())


@bp.post("/api/gpu/desktop-mode")
def set_gpu_desktop_mode():
    body = json_body()
    try:
        return jsonify(gpu_mode.set_desktop_mode(str(body.get("mode", "")).strip()))
    except gpu_mode.GpuModeError as e:
        return error(str(e))


@bp.post("/api/gpu/desktop-mode/restart")
def restart_desktop_session():
    try:
        return jsonify(gpu_mode.restart_session())
    except gpu_mode.GpuModeError as e:
        return error(str(e))


# ------------------------------------------------------------------ monitors and workspaces
@bp.get("/api/monitors")
def list_monitors():
    return jsonify(monitors.describe())


@bp.post("/api/monitors/arrange")
def arrange_monitors():
    body = json_body()
    try:
        return jsonify(monitors.arrange(body.get("monitors", []), confirm=bool(body.get("confirm"))))
    except monitors.MonitorError as e:
        return error(str(e))


@bp.post("/api/monitors/project")
def project_monitors():
    """Extend, duplicate, or use one display only."""
    body = json_body()
    try:
        return jsonify(monitors.project(str(body.get("mode", "")), body.get("name"), confirm=bool(body.get("confirm"))))
    except monitors.MonitorError as e:
        return error(str(e))


@bp.post("/api/monitors/<any(keep, revert, identify):action>")
def monitors_action(action):
    try:
        return jsonify(getattr(monitors, action)())
    except monitors.MonitorError as e:
        return error(str(e))


@bp.get("/api/workspaces")
def list_workspaces():
    return jsonify(workspaces.describe())


@bp.post("/api/workspaces/switch")
def switch_workspace():
    body = json_body()
    try:
        return jsonify(workspaces.switch(int(body["workspace"])))
    except (workspaces.WorkspaceError, KeyError, TypeError, ValueError) as e:
        return error(str(e))


@bp.post("/api/workspaces/move")
def move_window():
    body = json_body()
    try:
        return jsonify(workspaces.move(str(body.get("address", "")),
                                       int(body["workspace"]), bool(body.get("follow", False))))
    except (workspaces.WorkspaceError, KeyError, TypeError, ValueError) as e:
        return error(str(e))


# ------------------------------------------------------------------ night light
@bp.get("/api/nightlight")
def night_light_state():
    return jsonify(night_light.describe())


@bp.post("/api/nightlight")
def set_night_light():
    body = json_body()
    try:
        return jsonify(night_light.set_mode(
            str(body.get("mode")),
            permanent_temp=body.get("permanent_temp"),
            day_temp=body.get("day_temp"), day_time=body.get("day_time"),
            night_temp=body.get("night_temp"), night_time=body.get("night_time")))
    except (night_light.NightLightError, TypeError, ValueError) as e:
        return error(str(e))
