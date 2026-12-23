"""Profiles, Stability mode, charge to 100% once, backup and factory reset."""
from __future__ import annotations

from flask import Blueprint, jsonify

from ..hw import sysfs
from ..tuning import backup, charge_limit, config_store, profiles, stability
from .json_api import error, json_body, object_field

bp = Blueprint("tuning", __name__)


# ------------------------------------------------------------------ profiles
@bp.get("/api/profiles")
def list_profiles():
    return jsonify({"profiles": profiles.list_profiles(),
                    "config": {**config_store.config(), "stability_on": stability.is_on()}})


@bp.post("/api/profiles")
def save_profile():
    body = json_body()
    try:
        profiles.save_current(str(body.get("name", "")), str(body.get("description", "")),
                              bool(body.get("include_fans", True)))
    except ValueError as e:
        return error(str(e))
    return list_profiles()


@bp.post("/api/profiles/<name>/apply")
def apply_profile(name):
    try:
        results = profiles.apply(name)
    except ValueError as e:
        return error(str(e), 404)
    return jsonify({"results": results})


@bp.post("/api/profiles/<name>/boot")
def set_boot_profile(name):
    body = json_body()
    try:
        profiles.set_boot(name if body.get("enabled", True) else None)
    except ValueError as e:
        return error(str(e), 404)
    return list_profiles()


@bp.delete("/api/profiles/<name>")
def delete_profile(name):
    try:
        profiles.delete(name)
    except ValueError as e:
        return error(str(e))
    return list_profiles()


@bp.post("/api/reset")
def factory_reset():
    body = json_body()
    results = profiles.factory_reset(bool(body.get("delete_profiles")))
    return jsonify({"results": results})


# ------------------------------------------------------------------ Stability mode
@bp.get("/api/stability")
def stability_state():
    return jsonify(stability.state())


@bp.post("/api/stability")
def switch_stability():
    on = bool(json_body().get("enabled"))
    results = stability.turn_on() if on else stability.turn_off()
    return jsonify({"results": results, "config": config_store.config(), "state": stability.state()})


@bp.post("/api/stability/config")
def update_stability():
    body = json_body()
    try:
        results = stability.update(object_field(body, "items"), object_field(body, "fans"))
    except ValueError as e:
        return error(str(e))
    return jsonify({"results": results, "state": stability.state()})


@bp.post("/api/stability/reset")
def reset_stability():
    key = json_body().get("key")
    if key is not None and not isinstance(key, str):
        return error("key must be text")
    try:
        results = stability.reset(key)
    except ValueError as e:
        return error(str(e))
    return jsonify({"results": results, "state": stability.state()})


@bp.post("/api/stability/section")
def set_stability_section():
    body = json_body()
    try:
        results = stability.set_section(str(body.get("section")), str(body.get("mode")))
    except ValueError as e:
        return error(str(e))
    return jsonify({"results": results, "state": stability.state()})


@bp.post("/api/stability/boot")
def set_stability_boot():
    stability.set_boot(bool(json_body().get("enabled")))
    return jsonify(stability.state())


# ------------------------------------------------------------------ charge to 100% once
@bp.get("/api/battery/full-once")
def full_once_state():
    return jsonify(charge_limit.full_once_state())


@bp.post("/api/battery/full-once")
def set_full_once():
    try:
        if json_body().get("enabled", True):
            return jsonify(charge_limit.start_full_once())
        return jsonify(charge_limit.stop_full_once("cancelled"))
    except (charge_limit.ChargeLimitError, sysfs.SettingError) as e:
        return error(str(e))


# ------------------------------------------------------------------ backup
@bp.get("/api/backup")
def export_backup():
    return jsonify(backup.export())


@bp.post("/api/backup/inspect")
def inspect_backup():
    try:
        return jsonify(backup.inspect(json_body().get("data")))
    except backup.BackupError as e:
        return error(str(e))


@bp.post("/api/backup/restore")
def restore_backup():
    body = json_body()
    parts = body.get("parts", list(backup.PARTS))
    if not isinstance(parts, list):
        return error("parts must be a list")
    try:
        return jsonify(backup.restore(body.get("data"), parts))
    except backup.BackupError as e:
        return error(str(e))
