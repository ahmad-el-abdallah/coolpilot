#!/usr/bin/env python3
"""Starts the window offscreen against a fake CoolPilot service on a Unix socket and checks that it draws, asks for the
right things, and prints no QML warning.

    python3 window/tests/smoke.py path/to/coolpilot-window

Cases: every page, search, the Dashboard with a crash and a conflicting tool, a link that opens in the browser, one window at a
time, and a service that isn't running. Exit 0 when all pass.
"""
import json
import os
import socketserver
import subprocess
import sys
import tempfile
import threading
import time

NOW = time.time()
ANSWERS = {
    "/api/sensors": {"time": NOW, "cpu": {"temp": 61.4, "mhz": 2500, "mhz_max": 3100, "usage": 12.5, "load": [0.5, 0.4, 0.3], "cores": 8},
                     "ram": {"temps": [44, 46], "used_gb": 7.5, "total_gb": 15.1}, "ssd": {"temp": 40}, "fans": [2900, 2700],
                     "battery": {"percent": 80, "status": "Full", "volts": 15.2, "watts": 11.2, "ac": True, "health": 93},
                     "gpu": {"present": True, "state": "active", "name": "Test GPU", "temp": 47, "watts": 11.8, "usage": 3, "pstate": "P8"},
                     "profile": "balanced"},
    "/api/battery/full-once": {"available": True, "active": False, "since": None, "until": None, "back_to": 80, "percent": 80, "last": None},
}
# Answers copied from the old demo server (they were the real shapes of the Python service), so the pages get them.
FIXTURES = os.path.join(os.path.dirname(os.path.abspath(__file__)), "fixtures")
for name, path in (("settings", "/api/settings"), ("stability", "/api/stability"), ("fans", "/api/fans"), ("alerts", "/api/alerts"),
                   ("gpu-desktop-mode", "/api/gpu/desktop-mode"), ("monitors", "/api/monitors"), ("workspaces", "/api/workspaces"),
                   ("pointer", "/api/pointer"), ("pointer-input-lua", "/api/pointer/input-lua"), ("keyboard", "/api/keyboard"),
                   ("nightlight", "/api/nightlight"), ("profiles", "/api/profiles"), ("system", "/api/system"), ("blackbox", "/api/blackbox"),
                   ("blackbox-crashes", "/api/blackbox/crashes"), ("history-24h", "/api/history?range=24h"), ("report-30", "/api/report?days=30"),
                   ("diag", "/api/diag"), ("diag-logs", "/api/diag/logs"), ("diag-crashes", "/api/diag/crashes"),
                   ("processes", "/api/processes"), ("vibe", "/api/vibe"), ("omega-agent", "/api/omega-agent"), ("wipe-files", "/api/wipe-files"),
                   ("wipe-files-trash", "/api/wipe-files/trash"), ("wipe-files-leftovers", "/api/wipe-files/leftovers"), ("wipe-files-drives", "/api/wipe-files/drives"),
                   ("docker-available", "/api/docker/available"),
                   ("docker-daemon-status", "/api/docker/daemon/status"),
                   ("docker-containers", "/api/docker/containers"),
                   ("docker-stats", "/api/docker/stats"),
                   ("docker-images", "/api/docker/images"),
                   ("docker-networks", "/api/docker/networks"),
                   ("docker-volumes", "/api/docker/volumes"),
                   ("docker-system-df", "/api/docker/system/df"), ("docker-details", "/api/docker/containers/a1b2c3d4e5f6/details")):
    with open(os.path.join(FIXTURES, name + ".json")) as f:
        ANSWERS[path] = json.load(f)
# what the window asked for, as (path, status); and what it sent, as (path, body)
seen = []
posted = []
deleted = []


class SocketHandler(socketserver.StreamRequestHandler):
    """The service's side of the socket: one JSON line in, one out."""
    def handle(self):
        for line in self.rfile:
            msg = json.loads(line)
            path = msg["path"]
            if msg["method"] == "GET":
                found = path in ANSWERS
                status, body = (200, ANSWERS[path]) if found else (404, {"error": "not found"})
                seen.append((path, status))
            elif msg["method"] == "DELETE":
                deleted.append(path)
                status, body = 200, {"ok": True}
            else:
                posted.append((path, msg.get("body") or {}))
                status, body = 200, {"ok": True}
            self.wfile.write(json.dumps({"status": status, "body": body}).encode() + b"\n")


def run(binary, sock, *extra, env_more=None):
    shot = os.path.join(tempfile.mkdtemp(prefix="coolpilot-window-"), "shot.png")
    env = {k: v for k, v in os.environ.items() if k not in ("HYPRLAND_INSTANCE_SIGNATURE", "WAYLAND_DISPLAY", "DISPLAY", "__EGL_VENDOR_LIBRARY_FILENAMES", "__GLX_VENDOR_LIBRARY_NAME")}
    # No desktop is touched: no session bus, no compositor, and the CPU draws (a CI container has no GPU).
    env.update(DBUS_SESSION_BUS_ADDRESS="unix:path=/nonexistent", QT_QUICK_BACKEND="software", QT_QPA_PLATFORM="offscreen", QT_FORCE_STDERR_LOGGING="1", OMARCHY_LOOK_SCREENSHOT=shot,
               OMARCHY_LOOK_SIZE="1280x900", OMARCHY_LOOK_DELAY_MS="2500", XDG_CONFIG_HOME=tempfile.mkdtemp(), COOLPILOT_VIBE_HOME=tempfile.mkdtemp(), COOLPILOT_OMEGA_HOME=tempfile.mkdtemp(), COOLPILOT_WIPE_HELPER="/nonexistent/coolpilot-wipe", COOLPILOT_WIPE_HOME=tempfile.mkdtemp())
    env.update(env_more or {})
    r = subprocess.run([binary, "--socket", sock, *extra], env=env, capture_output=True, text=True, timeout=60)
    return r, shot


def warnings(stderr):
    """What the window printed, minus Qt's own complaint that this test has no session bus."""
    lines = stderr.replace('")\n', '")').splitlines()
    return [l for l in lines if l.strip() and "org.freedesktop" not in l and "QDBusError" not in l]


def check(name, ok, why=""):
    print(("ok    " if ok else "FAIL  ") + name + ("" if ok else f"  ({why})"))
    return 0 if ok else 1


def main(binary):
    folder = tempfile.mkdtemp(prefix="coolpilot-window-sock-")
    sock = os.path.join(folder, "socket")
    unix = socketserver.ThreadingUnixStreamServer(sock, SocketHandler)
    unix.daemon_threads = True
    threading.Thread(target=unix.serve_forever, daemon=True).start()
    failed = 0

    others = {"/api/settings", "/api/stability", "/api/fans", "/api/alerts", "/api/gpu/desktop-mode", "/api/monitors", "/api/workspaces",
              "/api/pointer", "/api/pointer/input-lua", "/api/keyboard", "/api/nightlight", "/api/alerts", "/api/history?range=24h",
              "/api/blackbox", "/api/report?days=30", "/api/diag", "/api/diag/logs", "/api/diag/crashes",
              "/api/processes", "/api/vibe", "/api/omega-agent", "/api/wipe-files", "/api/wipe-files/trash", "/api/wipe-files/leftovers", "/api/wipe-files/drives", "/api/docker/available", "/api/docker/daemon/status", "/api/docker/containers", "/api/docker/stats", "/api/docker/images", "/api/docker/networks", "/api/docker/volumes", "/api/docker/system/df", "/api/docker/containers/a1b2c3d4e5f6/details"}
    r, shot = run(binary, sock)
    asked = {p for p, c in seen if c == 200 and p != "/"}
    failed += check("dashboard draws", r.returncode == 0 and os.path.exists(shot) and os.path.getsize(shot) > 10000, r.stderr[-300:])
    failed += check("no QML warnings", not warnings(r.stderr), r.stderr[-600:])
    failed += check("asks for what the page shows", set(ANSWERS) - others <= asked, f"asked {sorted(asked)}")

    # Starting on the Dashboard must not start the polls of the pages that aren't open.
    failed += check("an unopened page asks for nothing", not (others & asked), str(sorted(others & asked)))

    # Each page of phase 1b draws, prints no warning, and asks for what it shows and nothing more.
    pages = {"power": {"/api/sensors", "/api/settings"}, "battery": {"/api/sensors", "/api/settings", "/api/battery/full-once", "/api/alerts"},
             "gpu": {"/api/sensors", "/api/settings", "/api/gpu/desktop-mode"}, "fans": {"/api/sensors", "/api/fans"},
             "stability": {"/api/sensors", "/api/stability"},
             # phase 1c: the desktop pages
             "displays": {"/api/monitors"}, "workspaces": {"/api/workspaces"}, "nightlight": {"/api/nightlight"},
             "input": {"/api/pointer", "/api/pointer/input-lua", "/api/keyboard", "/api/settings"},
             # phase 1d: the records
             "alerts": {"/api/alerts"}, "system": {"/api/system"}, "profiles": {"/api/profiles", "/api/settings"},
             "history": {"/api/history?range=24h", "/api/blackbox", "/api/blackbox/crashes"}, "report": {"/api/report?days=30"},
             "diagnostics": {"/api/diag", "/api/diag/logs", "/api/diag/crashes"},
             # phase 1e: the tools
             "processes": {"/api/processes"}, "vibe": set(), "omega-agent": set(),
             "wipe": set(),
             # no stats on the first tab: they are only asked for while the Resources tab or a drawer is open
             "docker": {"/api/docker/available", "/api/docker/daemon/status", "/api/docker/containers"}}
    everything = set().union(*pages.values()) | {"/api/profiles", "/api/system", "/api/blackbox/crashes"}
    for page, wanted in pages.items():
        del seen[:]
        r, shot = run(binary, sock, "--page", page)
        asked = {p for p, c in seen if c == 200 and p != "/"}
        failed += check(f"{page} page draws without warnings", r.returncode == 0 and os.path.exists(shot) and os.path.getsize(shot) > 10000 and not warnings(r.stderr), (r.stderr[-500:]))
        failed += check(f"{page} page asks for what it shows", asked == wanted, f"asked {sorted(asked)}, wanted {sorted(wanted)}")

    # A display change waiting to be kept: the "Keep these display settings?" sheet opens by itself.
    real = ANSWERS["/api/monitors"]
    ANSWERS["/api/monitors"] = dict(real, confirm_seconds=12)
    r, shot = run(binary, sock, "--page", "displays")
    ANSWERS["/api/monitors"] = real
    failed += check("a change waiting to be kept draws its sheet without warnings", r.returncode == 0 and os.path.exists(shot) and not warnings(r.stderr), r.stderr[-400:])

    # A list with a finished look into a disk image, and one with a wipe running: they draw their own parts without warnings. The window starts the
    # wipe helper itself now, so a stand-in helper tells it what to show.
    fake = os.path.join(os.path.dirname(os.path.abspath(__file__)), "fake-wipe-helper.py")
    for mode, name in (("find", "a finished look for deleted files draws without warnings"), ("wiping", "a wipe in progress draws without warnings")):
        r, shot = run(binary, sock, "--page", "wipe", env_more={"COOLPILOT_WIPE_HELPER": fake, "FAKE_WIPE_MODE": mode})
        failed += check(name, r.returncode == 0 and os.path.exists(shot) and os.path.getsize(shot) > 10000 and not warnings(r.stderr), r.stderr[-400:])

    # Docker that isn't running: the page offers to start it, and asks for no containers.
    real = ANSWERS["/api/docker/available"]
    ANSWERS["/api/docker/available"] = {"available": False}
    del seen[:]
    r, shot = run(binary, sock, "--page", "docker")
    ANSWERS["/api/docker/available"] = real
    asked = {p for p, c in seen if c == 200 and p != "/"}
    failed += check("docker that isn't running draws without warnings", r.returncode == 0 and os.path.exists(shot) and not warnings(r.stderr), r.stderr[-400:])
    failed += check("and asks for no containers", "/api/docker/containers" not in asked, str(sorted(asked)))

    # Opening pages one after the other (and back) loads and drops them without a warning.
    r, shot = run(binary, sock, env_more={"OMARCHY_LOOK_TOUR": "stability,power,displays,input,workspaces,nightlight,history,report,diagnostics,alerts,profiles,system,processes,docker,wipe,vibe,omega-agent,fans", "OMARCHY_LOOK_DELAY_MS": "26000"})
    failed += check("pages come and go without warnings", "page=fans" in r.stdout and not warnings(r.stderr), r.stdout + r.stderr[-400:])

    # "/" opens the search; a setting found there takes you to its page, an action does what it says.
    del seen[:]
    r, shot = run(binary, sock, env_more={"OMARCHY_LOOK_TYPE": "/max cpu freq\n", "OMARCHY_LOOK_DELAY_MS": "4000"})
    failed += check("search finds a setting and opens its page", "page=power" in r.stdout and not warnings(r.stderr), r.stdout + r.stderr[-300:])
    r, shot = run(binary, sock, env_more={"OMARCHY_LOOK_TYPE": "/touchpad speed\n", "OMARCHY_LOOK_DELAY_MS": "4000"})
    failed += check("search finds a pointer speed and opens Input", "page=input" in r.stdout and not warnings(r.stderr), r.stdout + r.stderr[-300:])
    r, shot = run(binary, sock, env_more={"OMARCHY_LOOK_TYPE": "/backup\n", "OMARCHY_LOOK_DELAY_MS": "4000"})
    failed += check("search finds Backup and opens Profiles", "page=profiles" in r.stdout and not warnings(r.stderr), r.stdout + r.stderr[-300:])
    del deleted[:]
    r, shot = run(binary, sock, env_more={"OMARCHY_LOOK_TYPE": "/clear recent alerts\n", "OMARCHY_LOOK_DELAY_MS": "4000"})
    failed += check("search can send a DELETE", deleted == ["/api/alerts/recent"] and not warnings(r.stderr), f"{deleted} {r.stderr[-300:]}")
    del posted[:]
    r, shot = run(binary, sock, env_more={"OMARCHY_LOOK_TYPE": "/turn stability mode off\n", "OMARCHY_LOOK_DELAY_MS": "4000"})
    failed += check("search runs an action", ("/api/stability", {"enabled": False}) in posted and not warnings(r.stderr), f"{posted} {r.stderr[-300:]}")

    # A program the window starts must not get the variables that keep the window itself off the NVIDIA card.
    folder = tempfile.mkdtemp(prefix="coolpilot-open-")
    dump = os.path.join(folder, "env")
    opener = os.path.join(folder, "xdg-open")
    with open(opener, "w") as f:
        f.write(f'#!/bin/sh\nenv > "{dump}"\n')
    os.chmod(opener, 0o755)
    r, shot = run(binary, sock, env_more={"PATH": folder + ":" + os.environ["PATH"], "OMARCHY_LOOK_OPEN": "http://example.invalid/"})
    time.sleep(0.5)
    got = open(dump).read() if os.path.exists(dump) else None
    failed += check("a link opens in the user's browser", got is not None, "xdg-open was not started")
    leaked = [v for v in ("__EGL_VENDOR_LIBRARY_FILENAMES", "__GLX_VENDOR_LIBRARY_NAME") if got and (v + "=") in got]
    failed += check("what it starts doesn't inherit the graphics variables", got is not None and not leaked, str(leaked))

    # The service is gone: the window still draws, and says so.
    unix.shutdown()
    unix.server_close()
    r, shot = run(binary, sock)
    failed += check("service not running", r.returncode == 0 and os.path.exists(shot) and not warnings(r.stderr), r.stderr[-300:])

    # One window at a time: a second start tells the first and ends at once with 0
    name = os.path.join(tempfile.mkdtemp(), "instance")
    env = {k: v for k, v in os.environ.items() if k not in ("HYPRLAND_INSTANCE_SIGNATURE", "WAYLAND_DISPLAY", "DISPLAY")}
    env.update(DBUS_SESSION_BUS_ADDRESS="unix:path=/nonexistent", QT_QUICK_BACKEND="software", QT_QPA_PLATFORM="offscreen", COOLPILOT_WINDOW_INSTANCE=name,
               XDG_CONFIG_HOME=tempfile.mkdtemp(), COOLPILOT_VIBE_HOME=tempfile.mkdtemp(), COOLPILOT_OMEGA_HOME=tempfile.mkdtemp(), COOLPILOT_WIPE_HELPER="/nonexistent/coolpilot-wipe")
    first = subprocess.Popen([binary, "--socket", "/nonexistent/coolpilot.sock"], env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    for _ in range(150):   # listening, not just started
        if os.path.exists(name) or first.poll() is not None:
            break
        time.sleep(0.1)
    started = time.time()
    second = subprocess.run([binary, "--socket", "/nonexistent/coolpilot.sock", "--page", "power"], env=env, capture_output=True, text=True, timeout=20)
    failed += check("a second window ends at once with 0 and the first keeps running", second.returncode == 0 and time.time() - started < 5 and first.poll() is None, f"{second.returncode} {second.stderr[-200:]}")
    first.terminate()
    out, err = first.communicate(timeout=20)
    failed += check("the first window had no warnings after being told", not warnings(err), err[-300:])
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1]))
