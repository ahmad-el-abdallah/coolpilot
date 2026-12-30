#!/usr/bin/env python3
"""Starts the window offscreen against a fake CoolPilot service on a Unix socket and checks that it draws, asks for the
right things, and prints no QML warning.

    python3 window/tests/smoke.py path/to/coolpilot-window

Cases: every page, search, a link that opens in the browser, one window at a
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
# The other answers have the real shapes of the service's.
FIXTURES = os.path.join(os.path.dirname(os.path.abspath(__file__)), "fixtures")
for name, path in (("settings", "/api/settings"), ("stability", "/api/stability"), ("fans", "/api/fans"), ("alerts", "/api/alerts"),
                   ("gpu-desktop-mode", "/api/gpu/desktop-mode"), ("monitors", "/api/monitors"), ("workspaces", "/api/workspaces"),
                   ("pointer", "/api/pointer"), ("pointer-input-lua", "/api/pointer/input-lua"), ("keyboard", "/api/keyboard"),
                   ("nightlight", "/api/nightlight"), ("profiles", "/api/profiles"), ("system", "/api/system"),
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
               OMARCHY_LOOK_SIZE="1280x900", OMARCHY_LOOK_DELAY_MS="2500", XDG_CONFIG_HOME=tempfile.mkdtemp(), COOLPILOT_VIBE_HOME=tempfile.mkdtemp(), COOLPILOT_OMEGA_HOME=tempfile.mkdtemp(), COOLPILOT_WIPE_HELPER="/nonexistent/coolpilot-wipe", COOLPILOT_RECOVER_HELPER="/nonexistent/coolpilot-recover", COOLPILOT_WIPE_HOME=tempfile.mkdtemp(),
               COOLPILOT_VBOXMANAGE="/nonexistent/VBoxManage", COOLPILOT_VM_HOME=tempfile.mkdtemp())
    env.update(env_more or {})
    r = subprocess.run([binary, "--socket", sock, *extra], env=env, capture_output=True, text=True, timeout=60)
    return r, shot


def stand_in(name, mode):
    """A stand-in helper that shows `mode`. A program of its own, because the window gives its helpers only the variables they need."""
    path = os.path.join(tempfile.mkdtemp(prefix="coolpilot-stand-in-"), name)
    with open(path, "w") as f:
        f.write(f'#!/bin/sh\nFAKE_MODE={mode} exec "{sys.executable}" "{os.path.join(os.path.dirname(os.path.abspath(__file__)), name)}" "$@"\n')
    os.chmod(path, 0o755)
    return path


def virtualbox(**more):
    """The environment for a stand-in VirtualBox with a machine in each state the page draws differently."""
    folder = tempfile.mkdtemp(prefix="coolpilot-vbox-")
    base = {"ostype": "Debian (64-bit)", "VMState": "poweroff", "memory": 4096, "cpus": 4, "vram": 128, "graphicscontroller": "vmsvga", "accelerate3d": "off", "audio": "pulse",
            "nic1": "bridged", "bridgeadapter1": "wlan0", "clipboard": "bidirectional", "draganddrop": "bidirectional", "defaultfrontend": "separate",
            "slots": {"SATA Controller-0-0": "/vm/disk.vdi", "SATA Controller-ImageUUID-0-0": "x", "SATA Controller-1-0": "emptydrive", "SATA Controller-IsEjected-1-0": "off"}}
    snapshot = {"SnapshotName": "clean-install", "SnapshotUUID": "a", "CurrentSnapshotUUID": "a", "SnapshotDescription": "Fresh installation"}
    machines = [{"name": "Windows 10", "ostype": "Windows 10 (64-bit)", "VMState": "running", "SessionName": "headless", "VideoMode": "1280,720,32", "GuestAdditionsRunLevel": 3, "nic1": "nat", **snapshot},
                {"name": "Kali Linux", **snapshot}, {"name": "Old machine", "VMState": "aborted", "defaultfrontend": "gui", "audio": "alsa", "memory": 2048, "cpus": 2}]
    with open(os.path.join(folder, "machines.json"), "w") as f:
        json.dump({"frontend": "separate", "machines": {f"{i}1111111-2222-3333-4444-555555555555": {**base, **m} for i, m in enumerate(machines)}}, f)
    os.makedirs(os.path.join(folder, "Downloads"))
    for name in ("kali-linux-2026.4-installer-amd64.iso", "Win10_22H2_English_x64.iso"):
        open(os.path.join(folder, "Downloads", name), "w").close()
    return {"COOLPILOT_VBOXMANAGE": os.path.join(os.path.dirname(os.path.abspath(__file__)), "fake-vboxmanage.py"), "FAKE_VBOX": folder, "COOLPILOT_VM_HOME": folder,
            "COOLPILOT_VBOXDRV": folder, **more}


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
              "/api/pointer", "/api/pointer/input-lua", "/api/keyboard", "/api/nightlight", 
              "/api/processes", "/api/vibe", "/api/omega-agent", "/api/wipe-files", "/api/wipe-files/trash", "/api/wipe-files/leftovers", "/api/wipe-files/drives", "/api/docker/available", "/api/docker/daemon/status", "/api/docker/containers", "/api/docker/stats", "/api/docker/images", "/api/docker/networks", "/api/docker/volumes", "/api/docker/system/df", "/api/docker/containers/a1b2c3d4e5f6/details"}
    r, shot = run(binary, sock)
    asked = {p for p, c in seen if c == 200 and p != "/"}
    failed += check("dashboard draws", r.returncode == 0 and os.path.exists(shot) and os.path.getsize(shot) > 10000, r.stderr[-300:])
    failed += check("no QML warnings", not warnings(r.stderr), r.stderr[-600:])
    failed += check("asks for what the page shows", set(ANSWERS) - others <= asked, f"asked {sorted(asked)}")

    # Starting on the Dashboard must not start the polls of the pages that aren't open.
    failed += check("an unopened page asks for nothing", not (others & asked), str(sorted(others & asked)))

    # Each page draws, prints no warning, and asks for what it shows and nothing more.
    pages = {"power": {"/api/sensors", "/api/settings"}, "battery": {"/api/sensors", "/api/settings", "/api/battery/full-once", "/api/alerts"},
             "gpu": {"/api/sensors", "/api/settings", "/api/gpu/desktop-mode"}, "fans": {"/api/sensors", "/api/fans"},
             "stability": {"/api/sensors", "/api/stability"},
             # the desktop pages
             "displays": {"/api/monitors"}, "workspaces": {"/api/workspaces"}, "nightlight": {"/api/nightlight"},
             "input": {"/api/pointer", "/api/pointer/input-lua", "/api/keyboard", "/api/settings"},
             # alerts, the laptop, profiles
             "alerts": {"/api/alerts"}, "system": {"/api/system"}, "profiles": {"/api/profiles", "/api/settings"},
             # the tools
             "processes": {"/api/processes"}, "vibe": set(), "omega-agent": set(),
             "wipe": set(), "vms": set(),
             # no stats on the first tab: they are only asked for while the Resources tab or a drawer is open
             "docker": {"/api/docker/available", "/api/docker/daemon/status", "/api/docker/containers"}}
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
    for mode, name in (("find", "a finished look for deleted files draws without warnings"), ("wiping", "a wipe in progress draws without warnings")):
        r, shot = run(binary, sock, "--page", "wipe", env_more={"COOLPILOT_WIPE_HELPER": stand_in("fake-wipe-helper.py", mode), "OMARCHY_LOOK_DELAY_MS": "8000"})
        failed += check(name, r.returncode == 0 and os.path.exists(shot) and os.path.getsize(shot) > 10000 and not warnings(r.stderr), r.stderr[-400:])

    # The Recover side, opened from the search: without its helper, with drives to choose, with files found, and with a deep scan running.
    for mode, name in (("", "without its helper"), ("drives", "with drives"), ("found", "with files"), ("deep", "while it scans")):
        r, shot = run(binary, sock, env_more={"OMARCHY_LOOK_TYPE": "/recover deleted files\n", "OMARCHY_LOOK_DELAY_MS": "9000", **({"COOLPILOT_RECOVER_HELPER": stand_in("fake-recover-helper.py", mode)} if mode else {})})
        failed += check(f"the Recover side {name} draws without warnings", "page=wipe" in r.stdout and os.path.exists(shot) and os.path.getsize(shot) > 10000 and not warnings(r.stderr), r.stdout + r.stderr[-600:])

    # Virtual machines: with machines, and with a VirtualBox whose kernel module isn't loaded. (Without VirtualBox: the page above.)
    for more, name in (({}, "with machines"), ({"COOLPILOT_VBOXDRV": "/nonexistent"}, "without the kernel module")):
        r, shot = run(binary, sock, "--page", "vms", env_more=virtualbox(OMARCHY_LOOK_DELAY_MS="5000", **more))
        failed += check(f"virtual machines {name} draw without warnings", r.returncode == 0 and os.path.exists(shot) and os.path.getsize(shot) > 10000 and not warnings(r.stderr), r.stderr[-600:])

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
    r, shot = run(binary, sock, env_more={"OMARCHY_LOOK_TOUR": "stability,power,displays,input,workspaces,nightlight,alerts,profiles,system,processes,docker,wipe,vibe,omega-agent,vms,fans", "OMARCHY_LOOK_DELAY_MS": "28000"})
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
               XDG_CONFIG_HOME=tempfile.mkdtemp(), COOLPILOT_VIBE_HOME=tempfile.mkdtemp(), COOLPILOT_OMEGA_HOME=tempfile.mkdtemp(), COOLPILOT_WIPE_HELPER="/nonexistent/coolpilot-wipe", COOLPILOT_RECOVER_HELPER="/nonexistent/coolpilot-recover", COOLPILOT_VBOXMANAGE="/nonexistent/VBoxManage")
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
