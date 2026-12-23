"""Set up Vibe, a desktop app for code projects."""
from __future__ import annotations

from flask import Blueprint, jsonify

from .. import vibe_app
from .json_api import error, json_body

bp = Blueprint("vibe_app", __name__)


@bp.get("/api/vibe")
def status():
    return jsonify(vibe_app.status())


@bp.post("/api/vibe/setup")
def start_setup():
    # a folder, checked and quoted by vibe_app, and two booleans: nothing else reaches a command line
    body = json_body()
    if not all(isinstance(body.get(k, True), bool) for k in ("folder_icon", "source")):
        return error("folder_icon and source must be true or false")
    try:
        return jsonify(vibe_app.start_setup(body.get("folder", vibe_app.DEFAULT_FOLDER),
                                            body.get("folder_icon", True), body.get("source", True)))
    except vibe_app.VibeAppError as e:
        return error(str(e))


@bp.post("/api/vibe/open")
def open_app():
    try:
        return jsonify(vibe_app.open_app())
    except vibe_app.VibeAppError as e:
        return error(str(e))


@bp.post("/api/vibe/remove")
def remove():
    try:
        return jsonify(vibe_app.remove())
    except vibe_app.VibeAppError as e:
        return error(str(e))
