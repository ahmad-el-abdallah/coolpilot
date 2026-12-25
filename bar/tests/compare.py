#!/usr/bin/env python3
"""Checks that coolpilot-bar prints the same as `coolpilot bar` (backend/coolpilot/cli.py), on fixed data.

    python3 bar/tests/compare.py path/to/coolpilot-bar

A tiny fake service answers on a free port with fixed status answers; both commands are run against it and
their JSON is compared as data (not as bytes: Python escapes the icon, Qt doesn't). Only the words of the
"service is down" reason may differ. Exit 0 when everything matches.
"""
import json
import os
import subprocess
import sys
import threading
from http.server import BaseHTTPRequestHandler, HTTPServer

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
BASE = {"device": "X", "profile": "balanced", "stability": False, "cpu_temp": 51.2, "cpu_mhz": 2345.6,
        "gpu_state": "active", "gpu_temp": 60, "fans": [3000, 2900], "fan_mode": "default", "battery": 80,
        "ac": True, "charge_limit": 80, "full_once": False, "new_crash": False}
CASES = {
    "running": BASE,
    "stability and crash": {**BASE, "stability": True, "new_crash": True, "profile": "quiet", "gpu_state": "suspended"},
    "rounds half to even (52.5, 53.5)": {**BASE, "cpu_temp": 52.5, "gpu_temp": 53.5},
    "turbo, charging once": {**BASE, "profile": "performance", "full_once": True, "ac": False},
    "unknown profile": {**BASE, "profile": "custom"},
    "nulls and missing": {"device": "Y", "profile": None, "cpu_temp": None, "cpu_mhz": None, "gpu_state": None,
                          "fans": [None, 4100], "battery": None, "charge_limit": None, "ac": None},
    "no fans": {**BASE, "fans": []},
}
current = {}


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.0"

    def do_GET(self):
        ok_host = self.headers.get("Host") == f"127.0.0.1:{self.server.server_port}"
        if self.path == "/" and ok_host:
            body, code, kind = b'<html><head><meta name="coolpilot-token" content="t0k"></head></html>', 200, "text/html"
        elif self.path == "/api/status?crash=1" and ok_host and self.headers.get("X-CoolPilot-Token") == "t0k":
            body, code, kind = json.dumps(current["status"]).encode(), 200, "application/json"
        else:
            body, code, kind = b'{"error": "forbidden"}', 403, "application/json"
        self.send_response(code)
        self.send_header("Content-Type", kind)
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


def run(argv, port, python_path=None):
    env = dict(os.environ, COOLPILOT_PORT=str(port))
    if python_path:
        env["PYTHONPATH"] = python_path
    r = subprocess.run(argv, env=env, capture_output=True, text=True, timeout=20)
    return json.loads(r.stdout)


def main(binary):
    server = HTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    port = server.server_port
    python = [sys.executable, "-m", "coolpilot.cli", "bar"]
    backend = os.path.join(ROOT, "backend")
    failed = 0
    for name, status in CASES.items():
        current["status"] = status
        a, b = run(python, port, backend), run([binary], port)
        print(("ok    " if a == b else "FAIL  ") + name)
        if a != b:
            failed += 1
            print(json.dumps(a, ensure_ascii=False, indent=1), json.dumps(b, ensure_ascii=False, indent=1), sep="\n")
    server.shutdown()
    server.server_close()

    # Nothing listens on this port any more: both must still print valid JSON of the error class.
    a, b = run(python, port, backend), run([binary], port)
    same = {k: v for k, v in a.items() if k != "tooltip"} == {k: v for k, v in b.items() if k != "tooltip"}
    same = same and b["tooltip"].startswith("CoolPilot: CoolPilot isn't running on http://127.0.0.1:%d" % port)
    print(("ok    " if same else "FAIL  ") + "service down")
    failed += not same
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1]))
