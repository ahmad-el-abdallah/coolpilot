"""What every route needs: the request's JSON and the error format."""
from __future__ import annotations

from flask import jsonify, request


def json_body():
    """The request's JSON, or {} when there is none (or it isn't valid)."""
    return request.get_json(silent=True) or {}


def error(msg: str, code: int = 400):
    return jsonify({"error": msg}), code
