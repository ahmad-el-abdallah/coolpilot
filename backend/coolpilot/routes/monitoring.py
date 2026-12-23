"""Processes, crash tests, the black box, history, the repair report and alerts."""
from __future__ import annotations

import re
import time

from flask import Blueprint, jsonify, request

from ..monitoring import alerts, blackbox, crash_diagnostics, processes, repair_report
from ..tuning import config_store
from .json_api import error, json_body, object_field, query_int

bp = Blueprint("monitoring", __name__)


# ------------------------------------------------------------------ processes
@bp.get("/api/processes")
def list_processes():
    limit = query_int("limit", 50, 0)
    procs = processes.get_processes(limit)
    swap = processes.get_swap_info()
    return jsonify({
        "processes": [
            {"pid": p.pid, "name": p.name, "rss_kb": p.rss_kb,
             "rss_gb": p.rss_gb, "pct_mem": p.pct_mem, "cmdline": p.cmdline}
            for p in procs
        ],
        "swap": swap,
    })


@bp.post("/api/processes/clean")
def clean_memory():
    body = json_body()
    compact = bool(body.get("compact", False))
    try:
        result = processes.drop_caches(compact)
    except RuntimeError as e:
        return error(str(e))
    return jsonify(result)


# ------------------------------------------------------------------ crash diagnostics
@bp.get("/api/diag")
def diagnostics_status():
    return jsonify(crash_diagnostics.status())


@bp.post("/api/diag/start")
def start_crash_test():
    body = json_body()
    try:
        return jsonify(crash_diagnostics.start(str(body.get("test")), int(body.get("minutes", 10))))
    except (crash_diagnostics.DiagError, ValueError, TypeError) as e:
        return error(str(e))


@bp.post("/api/diag/stop")
def stop_crash_test():
    return jsonify(crash_diagnostics.stop())


@bp.post("/api/diag/mark")
def mark_touched_area():
    try:
        return jsonify(crash_diagnostics.mark(str(json_body().get("area"))))
    except crash_diagnostics.DiagError as e:
        return error(str(e))


@bp.get("/api/diag/logs")
def list_test_logs():
    return jsonify({"logs": crash_diagnostics.logs(), "results": crash_diagnostics.results()})


@bp.get("/api/diag/logs/<name>")
def read_test_log(name):
    try:
        return jsonify(crash_diagnostics.read_log(name))
    except crash_diagnostics.DiagError as e:
        return error(str(e), 404)


@bp.get("/api/diag/report")
def diagnostics_report():
    try:
        return jsonify({"report": crash_diagnostics.report()})
    except crash_diagnostics.DiagError as e:
        return error(str(e))


@bp.get("/api/diag/crashes")
def crash_history():
    return jsonify({"boots": crash_diagnostics.crash_history(), "now": time.time()})


# ------------------------------------------------------------------ black box and history
@bp.get("/api/blackbox")
def blackbox_status():
    return jsonify(blackbox.status())


@bp.post("/api/blackbox")
def switch_blackbox():
    config_store.update_config(blackbox=bool(json_body().get("enabled")))
    return jsonify(blackbox.status())


@bp.get("/api/blackbox/crashes")
def recorded_crashes():
    return jsonify({"crashes": blackbox.crash_events(), "seen": config_store.config().get("crash_seen")})


@bp.get("/api/blackbox/crashes/<boot>")
def recorded_crash(boot):
    d = blackbox.crash_detail(boot) if re.fullmatch(r"[0-9a-f]{32}", boot) else None
    return jsonify(d) if d else error("no recording for that session", 404)


@bp.post("/api/blackbox/seen")
def mark_crash_seen():
    boot = str(json_body().get("boot", ""))
    if not re.fullmatch(r"[0-9a-f]{32}", boot):
        return error("bad session id")
    config_store.update_config(crash_seen=boot)
    return jsonify({"seen": boot})


@bp.get("/api/history")
def history():
    try:
        return jsonify(blackbox.history(request.args.get("range", "24h")))
    except ValueError as e:
        return error(str(e))


# ------------------------------------------------------------------ repair report
@bp.get("/api/report")
def build_repair_report():
    try:
        return jsonify(repair_report.build(int(request.args.get("days", 30))))
    except ValueError as e:
        return error(str(e))


@bp.post("/api/report/exclude")
def exclude_crash():
    body = json_body()
    boot = str(body.get("boot", ""))
    if not re.fullmatch(r"[0-9a-f]{32}", boot):
        return error("bad session id")
    return jsonify({"excluded": repair_report.set_excluded(boot, bool(body.get("excluded", True)))})


@bp.post("/api/report/symptoms")
def save_symptoms():
    return jsonify(repair_report.save_symptoms(json_body().get("symptoms", "")))


# ------------------------------------------------------------------ alerts
@bp.get("/api/alerts")
def alerts_state():
    return jsonify(alerts.state())


@bp.post("/api/alerts")
def update_alerts():
    body = json_body()
    object_field(body, "items")
    try:
        return jsonify(alerts.update(body))
    except ValueError as e:
        return error(str(e))


@bp.post("/api/alerts/test")
def send_test_alert():
    return jsonify(alerts.test())


@bp.delete("/api/alerts/recent")
def clear_recent_alerts():
    alerts.clear_recent()
    return jsonify(alerts.state())
