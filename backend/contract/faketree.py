"""The fake machine the contract tests run the service on: a sysfs tree in a temp folder, and the folders the service keeps its state in.

Nothing here imports the service. The tree mirrors the ASUS TUF A15 the program was born on; a test that needs other hardware changes the files
(see test_other_laptops.py). The folders are made once per run and handed to the service through the environment (see conftest.py).
"""
import json
import os
import shutil
import sys
import tempfile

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


def add_session(hypr=True):
    """A logged-in user with a session bus (the test's own user: the service isn't root here). With hypr: a running Hyprland
    (the lock file names a process that is alive, this one). Returns (uid, runtime dir, signature)."""
    uid = os.getuid()
    rundir = os.path.join(RUN_USER, str(uid))
    os.makedirs(rundir, exist_ok=True)
    open(os.path.join(rundir, "bus"), "w").close()
    sig = "sig1_1700000000"
    open(os.path.join(rundir, "wayland-1"), "w").close()   # the compositor's socket (a plain file here: only its name is looked at)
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
import json, re, sys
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
    with open(STATE, "w") as f:
        json.dump(st, f)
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
