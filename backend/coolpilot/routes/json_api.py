"""What every route needs: the request's JSON and the error format."""
from __future__ import annotations

from flask import abort, jsonify, request


def json_body():
    """The request's JSON object, or {} when there is none (or it isn't valid)."""
    body = request.get_json(silent=True)
    if body is None:
        return {}
    if not isinstance(body, dict):
        abort(400, "the request must be a JSON object")
    return body


def object_field(body: dict, name: str) -> dict:
    """An optional field that holds an object: {} when it's missing, a 400 answer when it's something else."""
    value = body.get(name)
    if value is None:
        return {}
    if not isinstance(value, dict):
        abort(400, f"{name} must be a JSON object")
    return value


def whole_number(value, name: str, low: int, high: int | None = None) -> int:
    """`value` as an int, or a 400 answer that names the field."""
    try:
        n = int(value)
    except (TypeError, ValueError, OverflowError):
        abort(400, f"{name} must be a whole number")
    if n < low or (high is not None and n > high):
        abort(400, f"{name} must be {low} or more" if high is None else f"{name} must be {low}-{high}")
    return n


def query_int(name: str, default: int, low: int) -> int:
    return whole_number(request.args.get(name, default), name, low)


def error(msg: str, code: int = 400):
    return jsonify({"error": msg}), code
