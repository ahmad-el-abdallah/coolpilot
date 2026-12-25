#!/usr/bin/env python3
"""Starts the window offscreen against a fake CoolPilot service and checks that it draws, asks for the
right things, and prints no QML warning.

    python3 window/tests/smoke.py path/to/coolpilot-window

Cases: the Dashboard with a crash and a conflicting tool, a page the window doesn't have yet, and a
service that isn't running. Exit 0 when all pass.
"""
import json
import os
import subprocess
import sys
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

NOW = time.time()
ANSWERS = {
    "/api/sensors": {"time": NOW, "cpu": {"temp": 61.4, "mhz": 2500, "mhz_max": 3100, "usage": 12.5, "load": [0.5, 0.4, 0.3], "cores": 8},
                     "ram": {"temps": [44, 46], "used_gb": 7.5, "total_gb": 15.1}, "ssd": {"temp": 40}, "fans": [2900, 2700],
                     "battery": {"percent": 80, "status": "Full", "volts": 15.2, "watts": 11.2, "ac": True, "health": 93},
                     "gpu": {"present": True, "state": "active", "name": "Test GPU", "temp": 47, "watts": 11.8, "usage": 3, "pstate": "P8"},
                     "profile": "balanced"},
    "/api/profiles": {"profiles": [], "config": {"stability_on": True, "active_profile": "Stability"}},
    "/api/system": {"conflicts": [{"unit": "tlp.service", "what": "manages CPU boost"}]},
    "/api/blackbox/crashes": {"crashes": [{"boot": "b1", "start": NOW - 4000, "end": NOW - 3600, "minutes": 7, "recorded": True, "summary": {}}], "seen": None},
    "/api/battery/full-once": {"available": True, "active": False, "since": None, "until": None, "back_to": 80, "percent": 80, "last": None},
}
seen = []


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def do_GET(self):
        ok_host = self.headers.get("Host") == f"127.0.0.1:{self.server.server_port}"
        if self.path == "/" and ok_host:
            code, body = 200, b'<html><head><meta name="coolpilot-token" content="t0k"></head></html>'
        elif self.path in ANSWERS and ok_host and self.headers.get("X-CoolPilot-Token") == "t0k":
            code, body = 200, json.dumps(ANSWERS[self.path]).encode()
        else:
            code, body = 403, b'{"error": "host not allowed"}'
        seen.append((self.path, code))
        self.send_response(code)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        try:
            self.wfile.write(body)
        except OSError:
            pass  # the window quit while it was waiting

    def log_message(self, *args):
        pass


def run(binary, port, *extra, env_more=None):
    shot = os.path.join(tempfile.mkdtemp(prefix="coolpilot-window-"), "shot.png")
    env = {k: v for k, v in os.environ.items() if k not in ("HYPRLAND_INSTANCE_SIGNATURE", "WAYLAND_DISPLAY", "DISPLAY", "__EGL_VENDOR_LIBRARY_FILENAMES", "__GLX_VENDOR_LIBRARY_NAME")}
    # No desktop is touched: no session bus, no compositor, and the CPU draws (a CI container has no GPU).
    env.update(DBUS_SESSION_BUS_ADDRESS="unix:path=/nonexistent", QT_QUICK_BACKEND="software", QT_QPA_PLATFORM="offscreen", QT_FORCE_STDERR_LOGGING="1", OMARCHY_LOOK_SCREENSHOT=shot,
               OMARCHY_LOOK_SIZE="1280x900", OMARCHY_LOOK_DELAY_MS="2500", XDG_CONFIG_HOME=tempfile.mkdtemp())
    env.update(env_more or {})
    r = subprocess.run([binary, "--port", str(port), *extra], env=env, capture_output=True, text=True, timeout=60)
    return r, shot


def warnings(stderr):
    """What the window printed, minus Qt's own complaint that this test has no session bus."""
    lines = stderr.replace('")\n', '")').splitlines()
    return [l for l in lines if l.strip() and "org.freedesktop" not in l and "QDBusError" not in l]


def check(name, ok, why=""):
    print(("ok    " if ok else "FAIL  ") + name + ("" if ok else f"  ({why})"))
    return 0 if ok else 1


def main(binary):
    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    server.daemon_threads = True
    threading.Thread(target=server.serve_forever, daemon=True).start()
    port = server.server_port
    failed = 0

    r, shot = run(binary, port)
    asked = {p for p, c in seen if c == 200}
    failed += check("dashboard draws", r.returncode == 0 and os.path.exists(shot) and os.path.getsize(shot) > 10000, r.stderr[-300:])
    failed += check("no QML warnings", not warnings(r.stderr), r.stderr[-600:])
    failed += check("asks for what the page shows", set(ANSWERS) <= asked, f"asked {sorted(asked)}")

    del seen[:]
    r, shot = run(binary, port, "--page", "fans")
    failed += check("page that isn't built yet", r.returncode == 0 and os.path.exists(shot) and not warnings(r.stderr), r.stderr[-300:])
    failed += check("a page that isn't open asks for nothing", not [p for p, c in seen if p.startswith("/api")], str(seen))

    # A program the window starts must not get the variables that keep the window itself off the NVIDIA card.
    folder = tempfile.mkdtemp(prefix="coolpilot-open-")
    dump = os.path.join(folder, "env")
    opener = os.path.join(folder, "xdg-open")
    with open(opener, "w") as f:
        f.write(f'#!/bin/sh\nenv > "{dump}"\n')
    os.chmod(opener, 0o755)
    r, shot = run(binary, port, env_more={"PATH": folder + ":" + os.environ["PATH"], "OMARCHY_LOOK_OPEN": "http://example.invalid/"})
    time.sleep(0.5)
    got = open(dump).read() if os.path.exists(dump) else None
    failed += check("a link opens in the user's browser", got is not None, "xdg-open was not started")
    leaked = [v for v in ("__EGL_VENDOR_LIBRARY_FILENAMES", "__GLX_VENDOR_LIBRARY_NAME") if got and (v + "=") in got]
    failed += check("what it starts doesn't inherit the graphics variables", got is not None and not leaked, str(leaked))

    server.shutdown()
    server.server_close()
    r, shot = run(binary, port)
    failed += check("service not running", r.returncode == 0 and os.path.exists(shot) and not warnings(r.stderr), r.stderr[-300:])
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1]))
