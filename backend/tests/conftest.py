"""Build a fake sysfs tree mirroring this laptop, before the app modules import."""
import os
import tempfile

import pytest

ROOT = tempfile.mkdtemp(prefix="coolpilot-sysfs-")
CONF = tempfile.mkdtemp(prefix="coolpilot-conf-")
os.environ["COOLPILOT_SYSFS_ROOT"] = ROOT
os.environ["COOLPILOT_CONFIG_DIR"] = CONF
os.environ["COOLPILOT_TOKEN"] = "test-token"
os.environ["COOLPILOT_DIST"] = os.path.join(ROOT, "dist")
os.environ["PATH"] = "/nonexistent"  # no powerprofilesctl / nvidia-smi / glmark2 in tests
os.environ["COOLPILOT_DIAG_DIR"] = tempfile.mkdtemp(prefix="coolpilot-diag-")
os.environ["COOLPILOT_DATA_DIR"] = tempfile.mkdtemp(prefix="coolpilot-data-")

ARM = "sys/class/firmware-attributes/asus-armoury/attributes"
FAN_HWMON = "sys/class/hwmon/hwmon9"
BATTERY = "sys/class/power_supply/BAT1"
CRASH_BOOT = "a" * 32


class RunResult:
    """What a faked subprocess.run returns."""
    def __init__(self, returncode=0, stdout=""):
        self.returncode, self.stdout = returncode, stdout


def w(rel, value):
    path = os.path.join(ROOT, rel)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(f"{value}\n")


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
        link = os.path.join(ROOT, "sys/bus/pci/devices", bdf)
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


@pytest.fixture(autouse=True)
def fresh_tree():
    build()
    for f in os.listdir(CONF):
        if f != "token":
            os.remove(os.path.join(CONF, f))
    data = os.environ["COOLPILOT_DATA_DIR"]
    for f in os.listdir(data):
        os.remove(os.path.join(data, f))
    yield


def read(rel):
    with open(os.path.join(ROOT, rel)) as f:
        return f.read().strip()


@pytest.fixture
def client():
    from coolpilot.app import create_app
    app = create_app("test-token")
    app.config["SERVER_NAME"] = "127.0.0.1:8787"  # makes the test client send this Host
    c = app.test_client()
    c.environ_base["HTTP_X_COOLPILOT_TOKEN"] = "test-token"
    return c
