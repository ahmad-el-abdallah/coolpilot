"""CoolPilot — Flask backend. Serves the built React app and the /api."""
from __future__ import annotations

import html
import os
import traceback

from flask import Flask, send_from_directory

from . import security
from .routes import desktop, docker, hardware, monitoring, omo_agent, system, tuning, vibe_app, wipe_files
from .routes.json_api import error

DIST = os.environ.get(
    "COOLPILOT_DIST", os.path.join(os.path.dirname(__file__), "..", "..", "frontend", "dist"))


def create_app(token: str | None = None) -> Flask:
    app = Flask(__name__, static_folder=None)
    app.config["MAX_CONTENT_LENGTH"] = 2 * 1024 * 1024  # biggest request: an imported backup
    token = token or security.load_token()
    security.install(app, token)
    for area in (hardware, desktop, tuning, monitoring, docker, vibe_app, omo_agent, wipe_files, system):
        app.register_blueprint(area.bp)

    @app.get("/")
    @app.get("/<path:path>")
    def ui(path: str = ""):
        if path.startswith("api/"):
            return error("not found", 404)
        dist = os.path.abspath(DIST)
        if path and os.path.isfile(os.path.join(dist, path)):
            return send_from_directory(dist, path)
        index = os.path.join(dist, "index.html")
        if not os.path.isfile(index):
            return "Frontend not built. Run: cd frontend && npm install && npm run build", 503
        with open(index) as f:
            page = f.read()
        meta = f'<meta name="coolpilot-token" content="{html.escape(token)}">'
        return page.replace("<head>", "<head>" + meta, 1), 200, {"Content-Type": "text/html"}

    @app.errorhandler(400)
    def _bad_request(e):
        return error(getattr(e, "description", "bad request"))

    @app.errorhandler(403)
    def _forbidden(e):
        return error(getattr(e, "description", "forbidden"), 403)

    @app.errorhandler(413)
    def _too_big(e):
        return error("that file is too big (2 MB at most)", 413)

    @app.errorhandler(500)
    def _internal_error(e):
        traceback.print_exc()  # into the service's log
        return error("internal server error", 500)

    return app
