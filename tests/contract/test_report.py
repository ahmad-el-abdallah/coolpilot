"""The repair report: the laptop, the warranty, the crashes the black box kept, the crash tests, and hardware errors the CPU reported."""
import json
import os
import tempfile
import time

from faketree import BIN, CRASH_BOOT, DIAG, w

from test_crash_history import CLEAN_BOOT, T, history_folder, wait_kept

MCE_LINES = ["2025-01-01T10:00:00+0000 host kernel: mce: [Hardware Error]: CPU 3: Machine Check: 0 Bank 5",
             "2025-01-01T10:00:01+0000 host kernel: [Hardware Error]: Corrected error",
             "2025-01-01T10:00:02+0000 host kernel: Machine check events logged"]


def local(ts, fmt):
    return time.strftime(fmt, time.localtime(ts))


def machine():
    w("proc/cpuinfo", "processor\t: 0\nmodel name\t: AMD Ryzen 7 7735HS\n")
    w("etc/os-release", 'NAME="Arch Linux"\nPRETTY_NAME="Arch Linux"')
    w("sys/class/dmi/id/bios_version", "FA507NVR.318")
    w("sys/class/dmi/id/bios_date", "01/02/2025")


def diag_logs():
    """A test that ended where the crash did, one that survived, one that was stopped, and one this version doesn't know."""
    logs = os.path.join(DIAG, "logs")
    os.makedirs(logs)
    crash_end = T - 3240
    for name, last in ((local(T - 3500, "%Y%m%d-%H%M%S") + "-cpu.log", local(crash_end, "%H:%M:%S") + ".0 tick"),
                       ("20250101-101010-idle.log", "10:15:00.0 done"),
                       ("20250101-111111-gpu.log", "11:12:00.0 done"),
                       ("20250101-121212-weird.log", "12:13:00.0 done")):
        with open(os.path.join(logs, name), "w") as f:
            f.write("header\n" + local(T - 3500, "%H:%M:%S") + ".0 start\n" + last + "\n")
    with open(os.path.join(DIAG, "results.txt"), "w") as f:
        f.write("survived idle Wed\n")


def fake(name, body):
    path = os.path.join(BIN, name)
    with open(path, "w") as f:
        f.write("#!/bin/sh\n" + body + "\n")
    os.chmod(path, 0o755)


def test_the_report(start_service):
    machine()
    diag_logs()
    s = start_service({"COOLPILOT_DATA_DIR": history_folder()}).client
    wait_kept(s)
    r = s.get("/api/report").get_json()
    assert abs(r["generated"] - time.time()) < 60 and r["window_days"] == 30
    assert r["device"] == {"name": "ASUS TUF Gaming A15 FA507NVR", "vendor": "ASUSTeK COMPUTER INC.", "model": "ASUS TUF Gaming A15 FA507NVR_FA507NVR",
                           "serial": "TESTSERIAL123", "bios": "FA507NVR.318 (01/02/2025)", "cpu": "AMD Ryzen 7 7735HS", "gpu": None,
                           "os": "Arch Linux", "kernel": os.uname().release}
    assert r["warranty"] is None and r["symptoms"] == ""
    assert r["summary"] == {"sessions": 2, "crashes": 1, "excluded": 0, "first_crash": T - 3240, "last_crash": T - 3240,
                            "recorded_crashes": 1, "stability_on": False, "blackbox_since": T - 7200}
    assert [c["boot"] for c in r["crashes"]] == [CRASH_BOOT] and r["crashes"][0]["recorded"] is True and r["excluded"] == []
    assert r["machine_checks"] == {"checked": False, "count": 0, "examples": []}
    assert sorted(t["test"] for t in r["tests"]) == ["cpu", "gpu", "idle"]
    by = {t["test"]: t for t in r["tests"]}
    assert by["cpu"]["result"] == "crashed" and by["idle"]["result"] == "survived" and by["gpu"]["result"] == "stopped"
    assert by["cpu"]["start"] == T - 3500 and by["cpu"]["end"] == T - 3240 and by["cpu"]["seconds"] == 260 and by["cpu"]["marks"] == 0
    assert by["idle"]["seconds"] == 290 and by["idle"]["marks"] == 0
    assert set(by["cpu"]) == {"test", "start", "end", "seconds", "marks", "result"}


def test_sessions_the_owner_says_were_on_purpose_are_left_out(start_service):
    machine()
    diag_logs()
    s = start_service({"COOLPILOT_DATA_DIR": history_folder()}).client
    wait_kept(s)
    assert s.post("/api/report/exclude", json={"boot": CRASH_BOOT}).get_json() == {"excluded": [CRASH_BOOT]}
    assert s.post("/api/report/exclude", json={"boot": CRASH_BOOT}).get_json() == {"excluded": [CRASH_BOOT]}
    r = s.get("/api/report").get_json()
    assert r["crashes"] == [] and r["excluded"] == [{"boot": CRASH_BOOT, "end": T - 3240, "minutes": 6.0}]
    assert r["summary"]["crashes"] == 0 and r["summary"]["excluded"] == 1 and r["summary"]["first_crash"] is None
    assert {t["test"]: t["result"] for t in r["tests"]}["cpu"] == "stopped"           # nothing ended where it did, any more
    assert s.post("/api/report/exclude", json={"boot": CRASH_BOOT, "excluded": False}).get_json() == {"excluded": []}
    assert s.get("/api/report").get_json()["summary"]["crashes"] == 1
    for bad in ({"boot": "nope"}, {}, {"boot": CLEAN_BOOT.upper()}):
        assert s.post("/api/report/exclude", json=bad).status_code == 400, bad


def test_the_report_keeps_what_the_owner_wrote(client):
    assert client.post("/api/report/symptoms", json={"symptoms": "x" * 5000}).get_json() == {"symptoms": "x" * 4000}
    assert client.post("/api/report/symptoms", json={"symptoms": 5}).get_json() == {"symptoms": "5"}
    assert client.post("/api/report/symptoms", json={}).get_json() == {"symptoms": ""}
    client.post("/api/system/warranty", json={"start": "2025-01-01", "end": "2027-01-01"})
    client.post("/api/report/symptoms", json={"symptoms": "Freezes."})
    r = client.get("/api/report?days=90").get_json()
    assert r["window_days"] == 90 and r["symptoms"] == "Freezes." and r["warranty"]["end"] == "2027-01-01"
    for days in ("14", "30", "90"):
        assert client.get("/api/report?days=" + days).status_code == 200
    for bad in ("7", "x", "30.5", ""):
        assert client.get("/api/report?days=" + bad).status_code == 400, bad


def test_hardware_errors_from_the_journal(start_service):
    fake("journalctl", f"""case "$*" in
  *"-k"*) printf '%s\\n' 'Started something' {' '.join("'" + x + "'" for x in MCE_LINES)} 'more' ;;
  *) printf '%s\\n' '[]' ;;
esac""")
    s = start_service({"COOLPILOT_DATA_DIR": tempfile.mkdtemp(prefix="coolpilot-contract-report-")}).client
    m = s.get("/api/report").get_json()["machine_checks"]
    assert m == {"checked": True, "count": 3, "examples": MCE_LINES}


def test_hardware_errors_from_the_kernel_log_without_a_journal(start_service):
    lines = [f"[ {i}.0] mce: [Hardware Error]: line {i}" for i in range(8)]
    fake("dmesg", "printf '%s\\n' 'boot' " + " ".join("'" + x + "'" for x in lines))
    s = start_service({"COOLPILOT_DATA_DIR": tempfile.mkdtemp(prefix="coolpilot-contract-report-")}).client
    m = s.get("/api/report").get_json()["machine_checks"]
    assert m == {"checked": True, "count": 8, "examples": lines[:5], "current_boot_only": True}
