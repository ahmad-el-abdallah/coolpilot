"""Omo Agent (local LLM) setup. The URLs keep the product's old name, omega-agent."""
from __future__ import annotations

from flask import Blueprint, jsonify

from .. import omo_agent
from .json_api import error, json_body

bp = Blueprint("omo_agent", __name__)


@bp.get("/api/omega-agent")
def status():
    return jsonify(omo_agent.status())


@bp.post("/api/omega-agent/setup")
def start_setup():
    body = json_body()
    # a whitelisted word and booleans only: nothing else from the request reaches the command line.
    # `variant` is the model choice (none/fast/quality/both); the older boolean `model` still works.
    if not all(isinstance(body.get(k, False), bool) for k in ("model", "cpu")):
        return error("model and cpu must be true or false")
    variant = body.get("variant")
    if variant is None:
        variant = "fast" if body.get("model", True) else "none"
    if variant not in omo_agent.VARIANTS:
        return error("variant must be one of: " + ", ".join(omo_agent.VARIANTS))
    try:
        return jsonify(omo_agent.start_setup(variant, body.get("cpu", False)))
    except omo_agent.OmoAgentError as e:
        return error(str(e))


@bp.post("/api/omega-agent/default")
def set_default_model():
    body = json_body()
    try:
        return jsonify(omo_agent.set_default_model(body.get("path")))
    except omo_agent.OmoAgentError as e:
        return error(str(e))


@bp.post("/api/omega-agent/open")
def open_app():
    try:
        return jsonify(omo_agent.open_app())
    except omo_agent.OmoAgentError as e:
        return error(str(e))
