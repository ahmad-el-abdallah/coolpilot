"""What /api/system tells about the laptop and the state it is in, and what the bar's /api/status polls."""
import os
import shutil

from faketree import ROOT, fake_tool, tool_calls, w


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
                 "features": {"fan_curves": True, "gpu_mode_switch": False}}


def test_a_machine_with_little_to_say(client):
    for f in ("sys_vendor", "product_name", "product_serial"):
        os.remove(os.path.join(ROOT, "sys/class/dmi/id", f))
    d = client.get("/api/system").get_json()
    assert d["device"] == "This laptop" and d["model"] is None and d["vendor"] is None and d["serial"] is None
    assert d["cpu"] is None and d["uptime_min"] == 0 and d["bios"] == {"version": None, "date": None}


def test_features_follow_the_machine(client):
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
                 "battery": 77, "ac": False, "charge_limit": 100, "full_once": False}
    os.remove(os.path.join(ROOT, "sys/class/hwmon/hwmon7/fan1_input"))
    assert client.get("/api/status").get_json()["fans"] == [None, 2700]


PCI = "sys/bus/pci/devices/0000:01:00.0"


def test_the_bar_gets_the_gpu_temperature_without_asking_each_time(start_service):
    """`coolpilot bar` asks every few seconds: nvidia-smi runs at most every 30 s, and never while the card sleeps (it would wake it)."""
    w(f"{PCI}/vendor", "0x10de")
    w(f"{PCI}/class", "0x030200")
    w(f"{PCI}/power/runtime_status", "suspended")
    fake_tool("nvidia-smi", "NVIDIA GeForce RTX 4060 Laptop GPU, 48, 12.50, 210, 810, 7, 512, 8188, P8, 570.144")
    client = start_service().client
    s = client.get("/api/status").get_json()
    assert (s["gpu_state"], s["gpu_temp"]) == ("suspended", None) and tool_calls("nvidia-smi") == []
    w(f"{PCI}/power/runtime_status", "active")
    for _ in range(3):
        s = client.get("/api/status").get_json()
        assert (s["gpu_state"], s["gpu_temp"]) == ("active", 48)
    assert len(tool_calls("nvidia-smi")) == 1
    w(f"{PCI}/power/runtime_status", "suspended")
    assert client.get("/api/status").get_json()["gpu_temp"] is None
