"""What /api/system tells about the laptop and the state it is in, and what the bar's /api/status polls."""
import os

import shutil

from faketree import CRASH_BOOT, ROOT, fake_tool, tool_calls, w

from test_crash_history import history_folder
from test_crash_tests import install_script


def test_system_info(client):
    w("proc/uptime", "7380.52 100.0")
    w("proc/cpuinfo", "model name\t: AMD Ryzen 7 7735HS\n")
    w("sys/class/dmi/id/bios_version", "FA507NVR.318")
    w("sys/class/dmi/id/bios_date", "01/02/2025")
    w("sys/devices/system/cpu/cpu0/cpufreq/scaling_driver", "amd-pstate-epp")
    w("sys/devices/system/cpu/cpu0/cpufreq/scaling_governor", "powersave")
    d = client.get("/api/system").get_json()
    assert d == {"device": "ASUS TUF Gaming A15 FA507NVR", "model": "ASUS TUF Gaming A15 FA507NVR_FA507NVR", "vendor": "ASUSTeK COMPUTER INC.",
                 "serial": "TESTSERIAL123", "bios": {"version": "FA507NVR.318", "date": "01/02/2025"}, "cpu": "AMD Ryzen 7 7735HS",
                 "kernel": os.uname().release, "hostname": os.uname().nodename, "uptime_min": 123, "cpu_driver": "amd-pstate-epp",
                 "governor": "powersave", "gpu_state": None, "warranty": None, "conflicts": [],
                 "features": {"fan_curves": True, "diagnostics": False, "gpu_mode_switch": False}}


def test_a_machine_with_little_to_say(client):
    for f in ("sys_vendor", "product_name", "product_serial"):
        os.remove(os.path.join(ROOT, "sys/class/dmi/id", f))
    d = client.get("/api/system").get_json()
    assert d["device"] == "This laptop" and d["model"] is None and d["vendor"] is None and d["serial"] is None
    assert d["cpu"] is None and d["uptime_min"] == 0 and d["bios"] == {"version": None, "date": None}


def test_features_follow_the_machine(client):
    install_script()
    assert client.get("/api/system").get_json()["features"]["diagnostics"] is True
    # an integrated GPU next to the NVIDIA one: the desktop can choose which draws it
    d = "sys/devices/pci0000:00/0000:00:08.1/0000:05:00.0"
    w(f"{d}/vendor", "0x1002")
    w(f"{d}/class", "0x030000")
    link = os.path.join(ROOT, "sys/bus/pci/devices/0000:05:00.0")
    os.symlink(os.path.join(ROOT, d), link)
    assert client.get("/api/system").get_json()["features"]["gpu_mode_switch"] is True
    shutil.rmtree(os.path.join(ROOT, "sys/class/hwmon/hwmon9"))             # no fan curves on this one
    assert client.get("/api/system").get_json()["features"]["fan_curves"] is False


def test_services_that_would_undo_the_changes_are_named(client):
    log = fake_tool("systemctl", "active\ninactive\nactive\ninactive\nunknown")
    conflicts = client.get("/api/system").get_json()["conflicts"]
    assert tool_calls("systemctl") == ["is-active asusd tlp auto-cpufreq tuned laptop-mode"]
    assert conflicts == [{"unit": "asusd", "what": "asusctl daemon - manages performance mode, fan curves and charge limit"},
                         {"unit": "auto-cpufreq", "what": "auto-cpufreq - manages CPU boost and frequency"}]
    assert log and client.get("/api/system").get_json()["conflicts"] == conflicts


def test_status_for_the_bar(client):
    s = client.get("/api/status").get_json()
    assert s == {"device": "ASUS TUF Gaming A15 FA507NVR", "profile": "balanced", "profiles": ["quiet", "balanced", "performance"], "stability": False,
                 "cpu_temp": 55.0, "cpu_mhz": 1500, "gpu_state": None, "gpu_temp": None, "fans": [2800, 2700], "fan_mode": "default",
                 "battery": 77, "ac": False, "charge_limit": 100, "full_once": False, "new_crash": False}
    os.remove(os.path.join(ROOT, "sys/class/hwmon/hwmon7/fan1_input"))
    assert client.get("/api/status").get_json()["fans"] == [None, 2700]


def test_the_bar_hears_about_a_new_crash_once(start_service):
    s = start_service({"COOLPILOT_DATA_DIR": history_folder()}).client
    assert s.get("/api/status").get_json()["new_crash"] is False                    # only when it asks (?crash=1)
    assert s.get("/api/status?crash=1").get_json()["new_crash"] is True
    s.post("/api/blackbox/seen", json={"boot": CRASH_BOOT})
    assert s.get("/api/status?crash=1").get_json()["new_crash"] is False


def test_an_old_crash_is_no_news(start_service):
    import tempfile
    from test_crash_history import T, seed
    folder = tempfile.mkdtemp(prefix="coolpilot-contract-crash-")
    seed(folder, CRASH_BOOT, T - 86400 * 9, 31)
    s = start_service({"COOLPILOT_DATA_DIR": folder}).client
    assert s.get("/api/status?crash=1").get_json()["new_crash"] is False
