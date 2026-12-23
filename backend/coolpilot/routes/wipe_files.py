"""Wipe files. The work runs in the coolpilot-wipe helper, as the desktop user."""
from __future__ import annotations

from flask import Blueprint, jsonify, request

from .. import wipe_files
from .json_api import error, json_body

bp = Blueprint("wipe_files", __name__)


def _reply(call, *args):
    try:
        return jsonify(call(*args))
    except wipe_files.WipeError as e:
        return error(str(e))


@bp.get("/api/wipe-files")
def status():
    return jsonify(wipe_files.service.status())


@bp.post("/api/wipe-files/add")
def add_paths():
    return _reply(wipe_files.service.add, json_body().get("paths"))


@bp.post("/api/wipe-files/remove")
def remove_item():
    return _reply(wipe_files.service.remove, json_body().get("id"))


@bp.post("/api/wipe-files/clear")
def clear_list():
    return _reply(wipe_files.service.clear)


@bp.post("/api/wipe-files/wipe")
def start_wipe():
    return _reply(wipe_files.service.wipe, json_body().get("clear_read_only", False))


@bp.post("/api/wipe-files/stop")
def stop():
    return _reply(wipe_files.service.stop)


@bp.get("/api/wipe-files/browse")
def browse():
    return _reply(wipe_files.service.browse, request.args.get("path", ""))


@bp.get("/api/wipe-files/drives")
def drives():
    return _reply(wipe_files.service.drives)


@bp.post("/api/wipe-files/space")
def wipe_free_space():
    return _reply(wipe_files.service.start_space, json_body().get("folder"))


@bp.post("/api/wipe-files/find")
def find_deleted():
    return _reply(wipe_files.service.find_deleted, json_body().get("path"))


@bp.get("/api/wipe-files/trash")
def trash():
    return _reply(wipe_files.service.trash)


@bp.get("/api/wipe-files/leftovers")
def leftovers():
    return _reply(wipe_files.service.leftovers)


@bp.post("/api/wipe-files/leftovers/remove")
def remove_leftovers():
    return _reply(wipe_files.service.remove_leftovers)
