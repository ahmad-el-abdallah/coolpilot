"""The fake machine the contract tests run the service on: a sysfs tree in a temp folder, and the folders the service keeps its state in.

Nothing here imports the service. The tree mirrors the ASUS TUF A15 the program was born on; a test that needs other hardware changes the files
(see test_other_laptops.py). The folders are made once per run and handed to the service through the environment (see conftest.py).
"""
import json
import os
import shutil
import sys
import tempfile
import atexit

_BASE = tempfile.mkdtemp(prefix="coolpilot-contract-sysfs-")
ROOT = os.path.join(_BASE, "machine")   # a link to the tree in use: reset() puts a whole new tree in its place in one step, so a service reading
_target = ROOT                          # the machine every 0.1 s never sees one half built
_trees = 0
CONF = tempfile.mkdtemp(prefix="coolpilot-contract-conf-")
DATA = tempfile.mkdtemp(prefix="coolpilot-contract-data-")
DIAG = tempfile.mkdtemp(prefix="coolpilot-contract-diag-")
BIN = tempfile.mkdtemp(prefix="coolpilot-contract-bin-")   # fake programs (nvidia-smi, docker, ...) go here, and this is the service's whole PATH
RUN_USER = tempfile.mkdtemp(prefix="coolpilot-contract-run-")  # an empty /run/user: the service must never find the real desktop
SESSION_HOME = tempfile.mkdtemp(prefix="coolpilot-contract-home-")  # the desktop user's home: the service never sees the real one (COOLPILOT_SESSION_HOME)
SERVICE_LOGS = tempfile.mkdtemp(prefix="coolpilot-contract-service-")  # what each service printed; kept for the whole run
LOGS = tempfile.mkdtemp(prefix="coolpilot-contract-logs-")  # what the fake programs were asked

ARM = "sys/class/firmware-attributes/asus-armoury/attributes"
FAN_HWMON = "sys/class/hwmon/hwmon9"
BATTERY = "sys/class/power_supply/BAT1"
CRASH_BOOT = "a" * 32


def w(rel, value):
    """Writes a file of the machine in one step (a service never reads it half written)."""
    path = os.path.join(_target, rel)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    tmp = path + ".part"
    with open(tmp, "w") as f:
        f.write(f"{value}\n")
    os.replace(tmp, path)


def build():
    w("sys/firmware/acpi/platform_profile", "balanced")
    w("sys/firmware/acpi/platform_profile_choices", "quiet balanced performance")
    w("sys/devices/system/cpu/cpufreq/boost", 1)
    for c in range(2):
        d = f"sys/devices/system/cpu/cpu{c}/cpufreq"
        w(f"{d}/boost", 1)
        w(f"{d}/scaling_max_freq", 3100000)
        w(f"{d}/scaling_min_freq", 411505)
        w(f"{d}/scaling_cur_freq", 1500000)
        w(f"{d}/cpuinfo_min_freq", 411505)
        w(f"{d}/cpuinfo_max_freq", 3100000)
        w(f"{d}/amd_pstate_max_freq", 4553983)
        w(f"{d}/energy_performance_preference", "balance_performance")
        w(f"{d}/energy_performance_available_preferences",
          "default performance balance_performance balance_power power custom")
    for attr, cur, lo, hi in [("ppt_pl1_spl", 80, 15, 80), ("ppt_pl2_sppt", 80, 35, 80),
                              ("ppt_pl3_fppt", 80, 35, 80), ("nv_dynamic_boost", 25, 5, 25),
                              ("nv_temp_target", 87, 75, 87)]:
        w(f"{ARM}/{attr}/current_value", cur)
        w(f"{ARM}/{attr}/min_value", lo)
        w(f"{ARM}/{attr}/max_value", hi)
        w(f"{ARM}/{attr}/default_value", cur)
    w(f"{ARM}/panel_overdrive/current_value", 1)
    w(f"{ARM}/panel_overdrive/possible_values", "0;1")
    w("sys/class/power_supply/BAT1/charge_control_end_threshold", 100)
    w("sys/class/power_supply/BAT1/voltage_now", 15000000)
    w("sys/class/power_supply/BAT1/power_now", 20000000)
    w("sys/class/power_supply/BAT1/capacity", 77)
    w("sys/class/power_supply/ACAD/online", 0)
    w("sys/class/power_supply/ACAD/type", "Mains")
    w("sys/class/power_supply/BAT1/type", "Battery")
    w("sys/class/power_supply/BAT1/scope", "System")
    w("sys/class/leds/asus::kbd_backlight/brightness", 1)
    w("sys/class/leds/asus::kbd_backlight/max_brightness", 3)
    w("sys/class/leds/asus::kbd_backlight/kbd_rgb_mode", "")  # write-only on real hardware
    w("sys/class/hwmon/hwmon5/name", "k10temp")
    w("sys/class/hwmon/hwmon5/temp1_input", 55000)
    w("sys/class/hwmon/hwmon9/name", "asus_custom_fan_curve")
    for fan in (1, 2):
        w(f"sys/class/hwmon/hwmon9/pwm{fan}_enable", 2)
        for i in range(1, 9):
            w(f"sys/class/hwmon/hwmon9/pwm{fan}_auto_point{i}_temp", 40 + i * 5)
            w(f"sys/class/hwmon/hwmon9/pwm{fan}_auto_point{i}_pwm", i * 20)
    # PCI: GPU behind its CPU root port, like the real laptop (bus/pci/devices are symlinks)
    tree = "sys/devices/pci0000:00"
    for bdf, rel, vendor, cls in [("0000:00:01.1", "0000:00:01.1", "0x1022", "0x060400"),
                                  ("0000:01:00.0", "0000:00:01.1/0000:01:00.0", "0x10de", "0x030000"),
                                  ("0000:04:00.0", "0000:04:00.0", "0x1344", "0x010802")]:
        d = f"{tree}/{rel}"
        w(f"{d}/vendor", vendor)
        w(f"{d}/class", cls)
        link = os.path.join(_target, "sys/bus/pci/devices", bdf)
        os.makedirs(os.path.dirname(link), exist_ok=True)
        if not os.path.islink(link):
            os.symlink(os.path.join(ROOT, d), link)
    w("proc/sys/kernel/random/boot_id", "11111111-2222-3333-4444-555555555555")
    w("sys/class/dmi/id/sys_vendor", "ASUSTeK COMPUTER INC.")
    w("sys/class/dmi/id/product_name", "ASUS TUF Gaming A15 FA507NVR_FA507NVR")
    w("sys/class/dmi/id/product_serial", "TESTSERIAL123")
    w("sys/class/hwmon/hwmon7/name", "asus")
    w("sys/class/hwmon/hwmon7/fan1_input", 2800)
    w("sys/class/hwmon/hwmon7/fan2_input", 2700)
    w("proc/stat", "cpu  100 0 100 800 0 0 0 0 0 0")
    w("proc/loadavg", "0.5 0.4 0.3 1/100 1")
    w("proc/meminfo", "MemTotal: 16000000 kB\nMemAvailable: 8000000 kB")


def use_battery_limits():
    """The narrower power ranges the firmware allows with the charger unplugged."""
    w("sys/class/power_supply/ACAD/online", 0)
    for attr, cur, lo, hi in [("nv_dynamic_boost", 0, 0, 0), ("ppt_pl1_spl", 45, 15, 65),
                              ("ppt_pl2_sppt", 54, 35, 65), ("ppt_pl3_fppt", 65, 35, 65)]:
        w(f"{ARM}/{attr}/current_value", cur)
        w(f"{ARM}/{attr}/min_value", lo)
        w(f"{ARM}/{attr}/max_value", hi)
        w(f"{ARM}/{attr}/default_value", cur)


def read(rel):
    with open(os.path.join(ROOT, rel)) as f:
        return f.read().strip()


def reset():
    """A fresh machine: the tree rebuilt from nothing (what an earlier test added is gone), the service's saved settings and history gone, no fake programs."""
    global _target, _trees
    _trees += 1
    stop_engine()
    new = os.path.join(_BASE, f"tree-{_trees}")
    _target = new
    try:
        build()
    finally:
        _target = ROOT
    old = os.path.realpath(ROOT) if os.path.islink(ROOT) else None
    link = ROOT + ".new"
    os.symlink(new, link)
    os.replace(link, ROOT)
    if old:
        shutil.rmtree(old, ignore_errors=True)
    for name in os.listdir(RUN_USER):   # logged-in sessions of the last test (the sockets of the services stay)
        if name.isdigit():
            shutil.rmtree(os.path.join(RUN_USER, name), ignore_errors=True)
    for folder in (CONF, DIAG, BIN, LOGS, SESSION_HOME):
        for f in os.listdir(folder):
            if f != "token":
                path = os.path.join(folder, f)
                shutil.rmtree(path) if os.path.isdir(path) and not os.path.islink(path) else os.remove(path)
    for f in os.listdir(DATA):
        if not f.startswith("blackbox.db"):   # the recorder holds this open; its tests clear it through the API
            os.remove(os.path.join(DATA, f))


_engine = None
atexit.register(lambda: stop_engine())
ENGINE_SOCKET = os.path.join(RUN_USER, "no-docker.sock")   # where DOCKER_HOST points (see conftest.py)
ENGINE_STATE = os.path.join(LOGS, "engine-state.json")
ENGINE_LOG = os.path.join(LOGS, "engine-requests.log")


def stop_engine():
    global _engine
    if _engine is not None:
        _engine.kill()
        _engine.wait()
        _engine = None
    try:
        os.remove(ENGINE_SOCKET)
    except OSError:
        pass


def fake_engine(containers=(), images=(), networks=(), volumes=(), stats=None, df=None, **more):
    """Starts a fake Docker Engine (fakeengine.py) on the socket DOCKER_HOST names, with this state; the previous one is stopped.
    `stall={"/images/create": 3}` makes it wait that many seconds before answering a path. Returns the state."""
    import socket
    import subprocess
    import time
    stop_engine()
    state = {"containers": list(containers), "images": list(images), "networks": list(networks), "volumes": list(volumes),
             "stats": stats or {}, "df": df or {"LayersSize": 0, "Images": [], "Containers": [], "Volumes": [], "BuildCache": []}, **more}
    engine_write(state)
    open(ENGINE_LOG, "w").close()
    global _engine
    _engine = subprocess.Popen([sys.executable, "-I", os.path.join(os.path.dirname(os.path.abspath(__file__)), "fakeengine.py"),
                                ENGINE_SOCKET, ENGINE_STATE, ENGINE_LOG])
    deadline = time.time() + 10
    while time.time() < deadline:
        try:
            with socket.socket(socket.AF_UNIX) as c:
                c.connect(ENGINE_SOCKET)
            return state
        except OSError:
            time.sleep(0.02)
    raise RuntimeError("the fake Engine did not start")


def engine_read():
    with open(ENGINE_STATE) as f:
        return json.load(f)


def engine_write(state):
    tmp = ENGINE_STATE + ".part"
    with open(tmp, "w") as f:
        json.dump(state, f)
    os.replace(tmp, ENGINE_STATE)


def engine_requests(skip=("/_ping", "/version")):
    """What the service asked the fake Engine so far: [{method, path, query, body}]."""
    try:
        with open(ENGINE_LOG) as f:
            rows = [json.loads(l) for l in f if l.strip()]
    except OSError:
        return []
    return [r for r in rows if r["path"] not in skip]


def _hex(seed):
    import hashlib
    return hashlib.sha256(seed.encode()).hexdigest()


def engine_container(name, image="nginx:latest", status="running", labels=None, ports=None, restart="no", created="2026-12-20T10:11:12.123456789Z",
                     mounts=(), networks=None, env=(), tty=False, **host):
    """A container as `docker inspect` shows it."""
    running = status in ("running", "paused", "restarting")
    return {
        "Id": _hex("c-" + name), "Created": created, "Name": "/" + name,
        "State": {"Status": status, "Running": running, "Paused": status == "paused", "ExitCode": 0 if running else 137,
                  "StartedAt": "2026-12-21T08:00:01.5Z" if running else "2026-12-21T08:00:01.5Z", "FinishedAt": "0001-01-01T00:00:00Z" if running else "2026-12-22T09:30:00.25Z"},
        "Config": {"Image": image, "Labels": labels if labels is not None else {}, "Env": list(env) or ["PATH=/usr/bin"], "Cmd": ["nginx", "-g", "daemon off;"],
                   "Entrypoint": ["/docker-entrypoint.sh"], "WorkingDir": "/", "User": "", "Hostname": _hex("h-" + name)[:12], "Domainname": "", "Tty": tty},
        "HostConfig": {"RestartPolicy": {"Name": restart, "MaximumRetryCount": 0}, "NanoCpus": 0, "Memory": 0, "MemorySwap": 0, "CpusetCpus": "",
                       "CpuShares": 0, "BlkioWeight": 0, "OomScoreAdj": 0, "OomKillDisable": False, **host},
        "NetworkSettings": {"Ports": ports if ports is not None else {}, "Networks": networks if networks is not None else
                            {"bridge": {"IPAddress": "172.17.0.2", "Gateway": "172.17.0.1", "MacAddress": "02:42:ac:11:00:02"}}},
        "Mounts": list(mounts),
    }


def engine_image(tags, size=50 * 1024 * 1024, created="2026-12-01T00:00:00.5Z", seed=None):
    return {"Id": "sha256:" + _hex("i-" + (seed or ",".join(tags))), "RepoTags": list(tags), "Size": size, "Created": created}


def engine_network(name, driver="bridge", scope="local", containers=()):
    return {"Id": _hex("n-" + name), "Name": name, "Driver": driver, "Scope": scope,
            "Containers": {cid: {"Name": "x"} for cid in containers}, "Options": {}}


def engine_volume(name, driver="local", size=None):
    v = {"Name": name, "Driver": driver, "Mountpoint": f"/var/lib/docker/volumes/{name}/_data", "Labels": None, "Scope": "local", "Options": None}
    if size is not None:
        v["UsageData"] = {"Size": size, "RefCount": 1}
    return v


def config(name="config.json"):
    """One of the service's saved files, as it is on disk now ({} if it isn't there)."""
    try:
        with open(os.path.join(CONF, name)) as f:
            return json.load(f)
    except OSError:
        return {}


def write_config(name="config.json", **keys):
    """Put keys into a saved file, as an older version of the program would have left them."""
    data = config(name)
    data.update(keys)
    with open(os.path.join(CONF, name), "w") as f:
        json.dump(data, f)


def fake_tool(name, answer="", code=0):
    """Puts a program called `name` on the service's PATH. It adds its arguments, one line per call, to
    LOGS/<name>.log and prints `answer`. Returns the log path. Call again to change the answer.
    (Only shell built-ins: the service's PATH holds nothing else.)"""
    log = os.path.join(LOGS, name + ".log")
    path = os.path.join(BIN, name)
    quoted = "'" + answer.replace("'", "'\\''") + "'"
    with open(path, "w") as f:
        f.write(f'#!/bin/sh\necho "$*" >> "{log}"\n[ -z {quoted} ] || printf \'%s\\n\' {quoted}\nexit {code}\n')
    os.chmod(path, 0o755)
    return log


def fake_script(name, body):
    """Like fake_tool, but with a shell `body` that decides the answer from "$@" (`case "$*" in ... esac`). The arguments are logged first.
    Only shell built-ins: the service's PATH holds nothing else."""
    log = os.path.join(LOGS, name + ".log")
    path = os.path.join(BIN, name)
    with open(path, "w") as f:
        f.write(f'#!/bin/sh\necho "$*" >> "{log}"\n{body}\n')
    os.chmod(path, 0o755)
    return log


def socket_file(path):
    """A real Unix socket file (nothing listens on it): QDir hides sockets unless it is told not to, and only a real one shows that."""
    import socket
    if os.path.exists(path):
        os.remove(path)
    with socket.socket(socket.AF_UNIX) as s:
        s.bind(path)


def add_session(hypr=True, wayland=True):
    """A logged-in user with a session bus (the test's own user: the service isn't root here). With hypr: a running Hyprland
    (the lock file names a process that is alive, this one). Returns (uid, runtime dir, signature)."""
    uid = os.getuid()
    rundir = os.path.join(RUN_USER, str(uid))
    os.makedirs(rundir, exist_ok=True)
    socket_file(os.path.join(rundir, "bus"))   # the session bus: a real socket, as in a real /run/user
    sig = "sig1_1700000000"
    if wayland:
        socket_file(os.path.join(rundir, "wayland-1"))   # the compositor's socket: a real one, as a listing that skips sockets would miss it
    if hypr:
        d = os.path.join(rundir, "hypr", sig)
        os.makedirs(d, exist_ok=True)
        with open(os.path.join(d, "hyprland.lock"), "w") as f:
            f.write(f"{os.getpid()}\nwayland-1\n")
    return uid, rundir, sig


def tool_calls(name):
    """The argument lines a fake tool was called with so far."""
    try:
        with open(os.path.join(LOGS, name + ".log")) as f:
            return f.read().splitlines()
    except OSError:
        return []


MODES = ["1920x1080@60.00Hz", "1920x1080@74.97Hz", "1280x720@60.00Hz"]
HYPR_STATE = os.path.join(LOGS, "hypr-state.json")

# A Hyprland that keeps what it was told: hyprctl reads its state from a file and `reload` re-reads monitors.lua like the real one (with its quirks:
# mirrorOf is the other monitor's *number*, a mirror that can't work stays a plain monitor, a config error shows once the block is there).
_HYPRCTL = '''#!{python} -I
import json, os, re, sys
STATE, HOME = {state!r}, {home!r}
with open({log!r}, "a") as f:
    f.write(" ".join(sys.argv[1:]) + "\\n")
with open(STATE) as f:
    st = json.load(f)
path = HOME + "/.config/hypr/monitors.lua"
def mode(text):
    m = re.match(r"(\\d+)x(\\d+)@([\\d.]+)", text)
    return int(m.group(1)), int(m.group(2)), float(m.group(3))
args = sys.argv[1:]
if args == ["-j", "monitors", "all"]:
    print(json.dumps(st["monitors"]))
elif args == ["configerrors"]:
    try:
        text = open(path).read()
    except OSError:
        text = ""
    print(st["error"] if "COOLPILOT" in text else "")
elif args == ["reload"]:
    try:
        text = open(path).read()
    except OSError:
        text = ""
    for m in st["monitors"]:
        m["mirrorOf"] = "none"
    rules = [dict(re.findall(r'(\\w+) = "?([^",]+?)"?(?:,| $)', line)) for line in re.findall(r"^hl\\.monitor\\(\\{{(.*)\\}}\\)$", text, re.MULTILINE)]
    try:
        conf = open(HOME + "/.config/hypr/hyprland.conf").read()
    except OSError:
        conf = ""
    for line in re.findall(r"^monitor = (.*)$", conf, re.MULTILINE):   # the older config, where the block is
        f = [p.strip() for p in line.split(",")]
        if f[1:] == ["disable"]:
            rules.append({{"output": f[0], "disabled": "true"}})
        else:
            rule = {{"output": f[0], "disabled": "false", "mode": f[1], "position": f[2], "scale": f[3], "transform": f[5]}}
            if "mirror" in f[6:]:
                rule["mirror"] = f[f.index("mirror") + 1]
            rules.append(rule)
    for rule in rules:
        m = next((m for m in st["monitors"] if m["name"] == rule["output"]), None)
        if m is None:
            continue
        if "disabled" in rule:
            m["disabled"] = rule["disabled"] == "true"
        if m["disabled"]:
            continue
        w, h, rate = mode(rule["mode"])
        x, y = re.match(r"(-?\\d+)x(-?\\d+)", rule["position"]).groups()
        m.update(width=w, height=h, refreshRate=rate, x=int(x), y=int(y), scale=float(rule["scale"]), transform=int(rule["transform"]))
        if "mirror" in rule and st["mirroring"]:
            m["mirrorOf"] = str(next(o["id"] for o in st["monitors"] if o["name"] == rule["mirror"]))
    with open(STATE + ".part", "w") as f:   # replaced whole, so a test reading it never sees it half written
        json.dump(st, f)
    os.replace(STATE + ".part", STATE)
else:
    sys.exit(1)
'''


def _hypr_monitor(number, name, make, model, x):
    return {"id": number, "name": name, "description": f"{make} {model}", "make": make, "model": model, "width": 1920, "height": 1080,
            "refreshRate": 60.001, "x": x, "y": 0, "scale": 1.25, "transform": 0, "focused": number == 0, "disabled": False,
            "mirrorOf": "none", "availableModes": MODES}


def hypr_write(state):
    tmp = HYPR_STATE + ".part"
    with open(tmp, "w") as f:
        json.dump(state, f)
    os.replace(tmp, HYPR_STATE)


def hypr_read():
    with open(HYPR_STATE) as f:
        return json.load(f)


def fake_hyprland():
    """A logged-in Hyprland on a laptop screen (eDP-1) and an external one (HDMI-A-1), both on. Returns its state: {"monitors", "error", "mirroring"}.
    `hypr_plug` unplugs and replugs; `hypr_write` sets the state; `tool_calls("hyprctl")` is what it was asked."""
    add_session()
    state = {"monitors": [_hypr_monitor(0, "HDMI-A-1", "WBT", "GOB24FHD75IPS", 0), _hypr_monitor(1, "eDP-1", "AU Optronics", "B156", 1536)],
             "error": "", "mirroring": True, "unplugged": []}
    hypr_write(state)
    path = os.path.join(BIN, "hyprctl")
    with open(path, "w") as f:
        f.write(_HYPRCTL.format(python=sys.executable, state=HYPR_STATE, home=SESSION_HOME, log=os.path.join(LOGS, "hyprctl.log")))
    os.chmod(path, 0o755)
    return state


def hypr_plug(name, plugged):
    """Unplug a monitor of the fake Hyprland, or put it back as it was when it went."""
    state = hypr_read()
    if plugged:
        state["monitors"] += [m for m in state["unplugged"] if m["name"] == name]
        state["unplugged"] = [m for m in state["unplugged"] if m["name"] != name]
    else:
        state["unplugged"] += [m for m in state["monitors"] if m["name"] == name]
        state["monitors"] = [m for m in state["monitors"] if m["name"] != name]
    hypr_write(state)


def hypr_monitor(name):
    return next(m for m in hypr_read()["monitors"] if m["name"] == name)


def fake_process(comm, env, pid=4242):
    """A program of the test's user in the fake /proc: its name and its environment (how KDE, GNOME and X11 sessions are told apart and found)."""
    d = os.path.join(ROOT, "proc", str(pid))
    os.makedirs(d, exist_ok=True)
    with open(os.path.join(d, "comm"), "w") as f:
        f.write(comm + "\n")
    with open(os.path.join(d, "environ"), "w") as f:
        f.write("".join(f"{k}={v}\0" for k, v in env.items()))


def _install(name, template, **fields):
    path = os.path.join(BIN, name)
    with open(path, "w") as f:
        f.write(template.format(python=sys.executable, log=os.path.join(LOGS, name + ".log"), **fields))
    os.chmod(path, 0o755)


def _state(name):
    return os.path.join(LOGS, name + "-state.json")


def fake_state_write(name, state):
    tmp = _state(name) + ".part"
    with open(tmp, "w") as f:
        json.dump(state, f)
    os.replace(tmp, _state(name))


def fake_state_read(name):
    with open(_state(name)) as f:
        return json.load(f)


# ------------------------------------------------------------------ Sway: swaymsg keeps its outputs in a file
_SWAYMSG = '''#!{python} -I
import json, re, sys
STATE = {state!r}
args = sys.argv[1:]
with open({log!r}, "a") as f:
    f.write(" ".join(args) + "\\n")
with open(STATE) as f:
    st = json.load(f)
if args[:3] == ["-t", "get_outputs", "-r"]:
    print(json.dumps(st["outputs"]))
    sys.exit(0)
if st.get("refuse"):
    print(st["refuse"])
    sys.exit(1)
words = args[0].split() if args else []
if words[:1] == ["output"] and len(words) >= 3:
    o = next(o for o in st["outputs"] if o["name"] == words[1])
    if words[2] == "disable":
        o["active"] = False
    elif words[2] == "enable":
        o["active"] = True
        m = re.match(r"output \\S+ enable mode (\\d+)x(\\d+)@([\\d.]+)Hz position (-?\\d+) (-?\\d+) scale ([\\d.]+) transform (\\S+)$", args[0])
        o["current_mode"] = {{"width": int(m.group(1)), "height": int(m.group(2)), "refresh": round(float(m.group(3)) * 1000)}}
        o["rect"].update(x=int(m.group(4)), y=int(m.group(5)))
        o["scale"], o["transform"] = float(m.group(6)), m.group(7)
    with open(STATE, "w") as f:
        json.dump(st, f)
'''


def _sway_output(name, make, model, serial, x):
    modes = [{"width": 1920, "height": 1080, "refresh": 60050}, {"width": 1920, "height": 1080, "refresh": 74973}, {"width": 1280, "height": 720, "refresh": 60000}]
    return {"name": name, "make": make, "model": model, "serial": serial, "active": True, "focused": name == "eDP-1", "scale": 1.0, "transform": "normal",
            "rect": {"x": x, "y": 0, "width": 1920, "height": 1080}, "current_mode": modes[0], "modes": modes, "non_desktop": False}


def fake_sway():
    """A Sway on a laptop screen (eDP-1) and an external one (HDMI-A-1): its socket, and a swaymsg that keeps its outputs (`fake_state_read("swaymsg")`)."""
    uid, rundir, _ = add_session(hypr=False)
    socket_file(os.path.join(rundir, "sway-ipc.1000.4242.sock"))
    state = {"outputs": [_sway_output("eDP-1", "AU Optronics", "B156", "0x0", 0), _sway_output("HDMI-A-1", "WBT", "GOB24FHD75IPS", "SN1", 1920)], "refuse": ""}
    fake_state_write("swaymsg", state)
    _install("swaymsg", _SWAYMSG, state=_state("swaymsg"))
    return state


# ------------------------------------------------------------------ KDE Plasma: kscreen-doctor keeps its outputs in a file
_KSCREEN = '''#!{python} -I
import json, sys
STATE = {state!r}
args = sys.argv[1:]
with open({log!r}, "a") as f:
    f.write(" ".join(args) + "\\n")
with open(STATE) as f:
    st = json.load(f)
if args == ["-j"]:
    print(json.dumps({{"outputs": st["outputs"]}}))
    sys.exit(0)
if st.get("refuse"):
    print(st["refuse"])
    sys.exit(0)   # Plasma exits with 0 when it says no
ROT = {{"none": 1, "left": 2, "inverted": 4, "right": 8}}
for a in args:
    _, name, what, *rest = a.split(".", 3) if a.count(".") >= 2 else (None, None, None)
    o = next(o for o in st["outputs"] if o["name"] == name)
    value = rest[0] if rest else ""
    if what == "disable":
        o["enabled"] = False
    elif what == "enable":
        o["enabled"] = True
    elif what == "mode":
        o["currentModeId"] = value
    elif what == "position":
        o["pos"] = dict(zip(("x", "y"), map(int, value.split(","))))
    elif what == "scale":
        o["scale"] = float(value)
    elif what == "rotation":
        o["rotation"] = ROT[value]
    elif what == "priority":
        o["priority"] = int(value)
    elif what == "mirror":
        o["replicationSource"] = 0 if value == "none" else next(p["id"] for p in st["outputs"] if p["name"] == value)
with open(STATE, "w") as f:
    json.dump(st, f)
'''


def _kde_output(number, name, vendor, model, x, priority):
    modes = [{"id": "1", "size": {"width": 1920, "height": 1080}, "refreshRate": 60.05}, {"id": "2", "size": {"width": 1920, "height": 1080}, "refreshRate": 74.97},
             {"id": "3", "size": {"width": 1280, "height": 720}, "refreshRate": 60.0}]
    return {"id": number, "name": name, "vendor": vendor, "model": model, "connected": True, "enabled": True, "currentModeId": "1", "modes": modes,
            "pos": {"x": x, "y": 0}, "scale": 1.0, "rotation": 1, "priority": priority, "replicationSource": 0}


def fake_kde():
    """A Plasma session (plasmashell in the fake /proc) with kscreen-doctor on a laptop screen and an external one."""
    uid, rundir, _ = add_session(hypr=False)
    fake_process("plasmashell", {"WAYLAND_DISPLAY": "wayland-1"})
    state = {"outputs": [_kde_output(1, "eDP-1", "AUO", "B156", 0, 1), _kde_output(2, "HDMI-A-1", "WBT", "GOB24FHD75IPS", 1920, 2)], "refuse": ""}
    fake_state_write("kscreen-doctor", state)
    _install("kscreen-doctor", _KSCREEN, state=_state("kscreen-doctor"))
    return state


# ------------------------------------------------------------------ X11: xrandr keeps its outputs in a file
_XRANDR = '''#!{python} -I
import json, sys
STATE = {state!r}
args = sys.argv[1:]
with open({log!r}, "a") as f:
    f.write(" ".join(args) + "\\n")
with open(STATE) as f:
    st = json.load(f)
if args == ["--query"]:
    print("Screen 0: minimum 320 x 200, current 3840 x 1080, maximum 16384 x 16384")
    for o in st["outputs"]:
        if not o["connected"]:
            print(o["name"] + " disconnected (normal left inverted right x axis y axis)")
            continue
        head = o["name"] + " connected" + (" primary" if o["primary"] else "")
        if o["on"]:
            w, h = o["mode"].split("@")[0].split("x")
            if o["rotate"] in ("left", "right"):
                w, h = h, w
            head += f" {{w}}x{{h}}+{{o['x']}}+{{o['y']}}" + (f" {{o['rotate']}}" if o["rotate"] != "normal" else "")
        print(head + " (normal left inverted right x axis y axis) 344mm x 194mm")
        for size, rates in o["modes"]:
            print("   " + size.ljust(13) + " ".join(r + ("*" if o["on"] and o["mode"] == size + "@" + r.rstrip("+") else "") + ("+" if i == 0 else "") for i, r in enumerate(rates)))
    sys.exit(0)
if st.get("refuse"):
    print(st["refuse"], file=sys.stderr)
    sys.exit(1)
current = None
i = 0
while i < len(args):
    a = args[i]
    if a == "--output":
        current = next(o for o in st["outputs"] if o["name"] == args[i + 1])
        current["primary"] = False
        i += 2
    elif a == "--off":
        current["on"] = False
        i += 1
    elif a == "--primary":
        current["primary"] = True
        i += 1
    else:
        v = args[i + 1]
        current["on"] = True
        if a == "--mode":
            current["size"] = v
        elif a == "--rate":
            current["mode"] = current["size"] + "@" + v
        elif a == "--pos":
            current["x"], current["y"] = map(int, v.split("x"))
        elif a == "--rotate":
            current["rotate"] = v
        i += 2
with open(STATE, "w") as f:
    json.dump(st, f)
'''


def _x_output(name, x, rates):
    return {"name": name, "connected": True, "on": True, "primary": False, "x": x, "y": 0, "rotate": "normal", "mode": "1920x1080@" + rates[0], "size": "1920x1080",
            "modes": [["1920x1080", rates], ["1280x720", ["60.00"]]]}


def fake_x11():
    """An X11 desktop (a program with DISPLAY in the fake /proc, no Wayland) with an xrandr that keeps its outputs: eDP-1 and HDMI-1, and a DP-1 that isn't connected."""
    uid, rundir, _ = add_session(hypr=False, wayland=False)
    fake_process("xfce4-session", {"DISPLAY": ":0", "XAUTHORITY": "/tmp/nowhere"})
    laptop, hdmi = _x_output("eDP-1", 0, ["60.05", "144.00"]), _x_output("HDMI-1", 1920, ["74.97", "60.00", "50.00"])
    laptop["primary"] = True
    hdmi["mode"] = "1920x1080@60.00"
    state = {"outputs": [laptop, hdmi, {"name": "DP-1", "connected": False}], "refuse": ""}
    fake_state_write("xrandr", state)
    _install("xrandr", _XRANDR, state=_state("xrandr"))
    return state


# ------------------------------------------------------------------ GNOME: gdbus answers like Mutter's DisplayConfig, and keeps what it was told
_GDBUS = '''#!{python} -I
import json, re, sys
STATE = {state!r}
args = sys.argv[1:]
with open({log!r}, "a") as f:
    f.write(" ".join(args) + "\\n")
with open(STATE) as f:
    st = json.load(f)

def text(x):
    if "'" in x and '"' not in x:
        return '"' + x.replace("\\\\", "\\\\\\\\") + '"'
    return "'" + x.replace("\\\\", "\\\\\\\\").replace("'", "\\\\'") + "'"

def number(x):
    return repr(float(x))

def props(d):
    return "{{" + ", ".join(f"{{text(k)}}: <{{v}}>" for k, v in d.items()) + "}}" if d else "@a{{sv}} {{}}"

def state_text():
    monitors = []
    for m in st["monitors"]:
        modes = []
        for mode in m["modes"]:
            p = {{}}
            if mode["id"] == m["current"]:
                p["is-current"] = "true"
            if mode.get("interlaced"):
                p["is-interlaced"] = "true"
            if mode.get("variable"):
                p["refresh-rate-mode"] = "'variable'"
            modes.append(f"({{text(mode['id'])}}, {{mode['w']}}, {{mode['h']}}, {{number(mode['rate'])}}, {{number(mode['preferred'])}}, "
                         f"[{{', '.join(number(s) for s in mode['scales'])}}], {{props(p)}})")
        mp = {{}}
        if m.get("builtin"):
            mp["is-builtin"] = "true"
        if m.get("display_name"):
            mp["display-name"] = text(m["display_name"])
        monitors.append(f"(({{text(m['name'])}}, {{text(m['vendor'])}}, {{text(m['product'])}}, {{text(m['serial'])}}), [{{', '.join(modes)}}], {{props(mp)}})")
    logical = []
    for lm in st["logical"]:
        conns = ", ".join("(" + ", ".join(text(v) for v in (n, *next((m["vendor"], m["product"], m["serial"]) for m in st["monitors"] if m["name"] == n))) + ")" for n in lm["monitors"])
        logical.append(f"({{lm['x']}}, {{lm['y']}}, {{number(lm['scale'])}}, uint32 {{lm['transform']}}, {{'true' if lm['primary'] else 'false'}}, [{{conns}}], @a{{{{sv}}}} {{{{}}}})")
    empty = "@a(iiduba(ssss)a{{sv}}) " if not logical else ""
    return f"(uint32 {{st['serial']}}, [{{', '.join(monitors)}}], {{empty}}[{{', '.join(logical)}}], {{{{'layout-mode': <uint32 {{st['layout_mode']}}>}}}})"

if st.get("silent"):
    sys.exit(0)
if "GetCurrentState" in args[-1]:
    print(state_text())
    sys.exit(0)
if st.get("refuse"):
    print("Error: GDBus.Error:org.freedesktop.DBus.Error.InvalidArgs: " + st["refuse"], file=sys.stderr)
    sys.exit(1)
if args[args.index("--method") + 1].endswith("ApplyMonitorsConfig"):
    serial, save, logical = args[-4:-1][0], args[-4:-1][1], args[-4:-1][2]
    if serial != f"uint32 {{st['serial']}}":
        print("Error: GDBus.Error:org.freedesktop.DBus.Error.AccessDenied: The requested configuration is based on stale information", file=sys.stderr)
        sys.exit(1)
    st["logical"] = []
    for x, y, scale, transform, primary, conns in re.findall(r"\\((-?\\d+), (-?\\d+), ([\\d.]+), uint32 (\\d+), (true|false), \\[(.*?)\\]\\)", logical):
        names = re.findall(r"\\('([^']+)', '([^']+)', @a\\{{sv\\}} \\{{\\}}\\)", conns)
        for n, mode_id in names:
            m = next(m for m in st["monitors"] if m["name"] == n)
            m["current"] = mode_id
        st["logical"].append({{"x": int(x), "y": int(y), "scale": float(scale), "transform": int(transform), "primary": primary == "true", "monitors": [n for n, _ in names]}})
    st["serial"] += 1
    with open(STATE, "w") as f:
        json.dump(st, f)
'''


def _gnome_monitor(name, vendor, product, serial, builtin=False, display_name=""):
    modes = [{"id": "1920x1080@60.050", "w": 1920, "h": 1080, "rate": 60.05, "preferred": 1.0, "scales": [1.0, 1.25, 1.5]},
             {"id": "1920x1080@74.973", "w": 1920, "h": 1080, "rate": 74.973, "preferred": 1.0, "scales": [1.0, 1.25, 1.5]},
             {"id": "1280x720@60.000", "w": 1280, "h": 720, "rate": 60.0, "preferred": 1.0, "scales": [1.0]}]
    return {"name": name, "vendor": vendor, "product": product, "serial": serial, "builtin": builtin, "display_name": display_name, "modes": modes,
            "current": modes[0]["id"]}


def fake_gnome():
    """A GNOME session (gnome-shell in the fake /proc) and a gdbus that answers GetCurrentState in GVariant text and keeps what ApplyMonitorsConfig sets.
    `fake_state_read("gdbus")` has the monitors, the logical monitors, the serial and `layout_mode`."""
    add_session(hypr=False)
    fake_process("gnome-shell", {"WAYLAND_DISPLAY": "wayland-1"})
    state = {"serial": 7, "layout_mode": 1,
             "monitors": [_gnome_monitor("eDP-1", "AUO", "B156", "0x0", True, 'Built-in "display", true < 2'), _gnome_monitor("HDMI-1", "WBT", "GOB", "0x1", False, "Don't panic")],
             "logical": [{"x": 0, "y": 0, "scale": 1.25, "transform": 0, "primary": True, "monitors": ["eDP-1"]},
                         {"x": 1536, "y": 0, "scale": 1.0, "transform": 0, "primary": False, "monitors": ["HDMI-1"]}],
             "refuse": "", "silent": False}
    fake_state_write("gdbus", state)
    _install("gdbus", _GDBUS, state=_state("gdbus"))
    return state
