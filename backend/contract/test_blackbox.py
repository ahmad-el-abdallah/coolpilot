"""The recorder, the history and the repair report, as far as the outside can see them.

Crashed sessions (a service killed without a clean shutdown, a history spanning minutes) need a seeded history:
phase 2d, when the history format is decided."""
import time

from faketree import CRASH_BOOT

SERVICE_ENV = {"COOLPILOT_BLACKBOX_INTERVAL": "0.1"}
NOW_BOOT = "11111111222233334444555555555555"


def _built(s):
    """The reading was taken after the fake machine was put together (a reading in the middle of putting it together is a different test's business)."""
    last = s["last"]
    return s["samples"] >= 3 and last and last["boot"] == NOW_BOOT and last["fan2"] == 2700 and last["load1"] == 0.5


def _status(client, until=_built, seconds=10):
    deadline = time.time() + seconds
    while time.time() < deadline:
        s = client.get("/api/blackbox").get_json()
        if until(s):
            return s
        time.sleep(0.1)
    raise AssertionError(s)


def test_the_recorder_reads_the_machine(client):
    s = _status(client)
    last = s["last"]
    assert s["running"] is True and s["enabled"] is True and s["interval"] == 0.1
    assert last["boot"] == NOW_BOOT and last["cpu_temp"] == 55.0
    assert last["fan1"] == 2800 and last["bat_w"] == 20.0 and last["ac"] == 0
    assert last["profile"] == "balanced" and last["stability"] == 0
    assert not any(k.startswith("pcie") for k in last)


def test_switching_the_recorder_off_stops_the_samples(client):
    _status(client)
    assert client.post("/api/blackbox", json={"enabled": False}).get_json()["enabled"] is False
    time.sleep(0.4)
    n = client.get("/api/blackbox").get_json()["samples"]
    time.sleep(0.6)
    assert client.get("/api/blackbox").get_json()["samples"] == n
    assert client.post("/api/blackbox", json={"enabled": True}).get_json()["enabled"] is True
    _status(client, lambda s: s["samples"] > n)


def test_crash_pages_ask_for_a_real_boot_id(client):
    assert client.get("/api/blackbox/crashes").get_json()["crashes"] == []
    assert client.get("/api/blackbox/crashes/" + "c" * 32).status_code == 404
    assert client.get("/api/blackbox/crashes/../../etc").status_code in (404, 405)
    assert client.post("/api/blackbox/seen", json={"boot": "nope"}).status_code == 400
    assert client.post("/api/blackbox/seen", json={"boot": CRASH_BOOT}).get_json()["seen"] == CRASH_BOOT
    assert client.get("/api/blackbox/crashes").get_json()["seen"] == CRASH_BOOT


def test_history_ranges(client):
    h = client.get("/api/history?range=6h").get_json()
    assert h["bucket"] == 60 and isinstance(h["points"], list) and h["crashes"] == []
    assert client.get("/api/history?range=1y").status_code == 400


def test_repair_report(client):
    _status(client)
    client.post("/api/report/symptoms", json={"symptoms": "Freezes when lifted under load."})
    r = client.get("/api/report").get_json()
    assert r["device"]["name"] == "ASUS TUF Gaming A15 FA507NVR" and r["device"]["serial"] == "TESTSERIAL123"
    assert r["symptoms"] == "Freezes when lifted under load."
    assert r["summary"]["crashes"] == 0 and r["crashes"] == []
    assert r["machine_checks"]["checked"] is False       # no journalctl or dmesg on the service's PATH
    assert "pcie" not in r
    assert client.post("/api/report/exclude", json={"boot": "x"}).status_code == 400
    assert client.get("/api/report?days=7").status_code == 400
    assert client.get("/api/report?days=14").status_code == 200
