"""Desktop alerts: the settings, and the alerts the service raises from what the machine reports."""
import time

from faketree import BATTERY, w, write_config

SERVICE_ENV = {"COOLPILOT_ALERT_CHECK_INTERVAL": "0.1"}     # a reading every 0.1 s instead of every 2 s

CPU_TEMP = "sys/class/hwmon/hwmon5/temp1_input"


def _wait_for(client, kind, seconds=8):
    deadline = time.time() + seconds
    while time.time() < deadline:
        recent = client.get("/api/alerts").get_json()["recent"]
        if any(a["kind"] == kind for a in recent):
            return [a for a in recent if a["kind"] == kind]
        time.sleep(0.1)
    return []


def _quiet(client, seconds=1.0):
    """No new alert for this long."""
    time.sleep(seconds)
    return client.get("/api/alerts").get_json()["recent"]


def test_alert_settings_roundtrip_and_validation(client):
    a = client.get("/api/alerts").get_json()
    assert a["enabled"] is True and {i["kind"] for i in a["items"]} == {"cpu_hot", "battery_low", "stability_off"}
    a = client.post("/api/alerts", json={"items": {"cpu_hot": {"threshold": 85}, "stability_off": {"enabled": False}}}).get_json()
    items = {i["kind"]: i for i in a["items"]}
    assert items["cpu_hot"]["threshold"] == 85 and items["stability_off"]["enabled"] is False
    assert client.post("/api/alerts", json={"enabled": False}).get_json()["enabled"] is False
    for bad in ({"items": {"cpu_hot": {"threshold": 200}}}, {"items": {"nope": {}}},
                {"items": {"stability_off": {"threshold": 5}}}, {"enabled": "yes"}):
        assert client.post("/api/alerts", json=bad).status_code == 400, bad


def test_battery_low_threshold_validation(client):
    for bad in (4, 51, "20", True):
        assert client.post("/api/alerts", json={"items": {"battery_low": {"threshold": bad}}}).status_code == 400, bad


def test_cpu_hot_alert_needs_a_few_hot_readings_and_raises_once(client):
    w(CPU_TEMP, 95000)
    hot = _wait_for(client, "cpu_hot")
    assert len(hot) == 1 and hot[0]["critical"]
    time.sleep(1)                                             # stays hot: no repeats
    assert len([a for a in client.get("/api/alerts").get_json()["recent"] if a["kind"] == "cpu_hot"]) == 1


def test_battery_low_alert_once_per_discharge(client):
    client.post("/api/alerts", json={"items": {"battery_low": {"threshold": 25}}})
    w(f"{BATTERY}/capacity", 40)
    assert _quiet(client, 0.6) == []
    w(f"{BATTERY}/capacity", 25)
    low = _wait_for(client, "battery_low")
    assert len(low) == 1 and low[0]["critical"]
    w(f"{BATTERY}/capacity", 18)
    assert len(_quiet(client, 0.8)) == 1                      # keeps draining: no repeat yet
    w(f"{BATTERY}/capacity", 10)                              # still unplugged at 10%: the final warning
    deadline = time.time() + 5
    while time.time() < deadline and len(client.get("/api/alerts").get_json()["recent"]) < 2:
        time.sleep(0.1)
    recent = client.get("/api/alerts").get_json()["recent"]
    assert len(recent) == 2 and recent[0]["critical"] and "10%" in recent[0]["title"]


def test_battery_low_is_quiet_on_the_charger_and_when_switched_off(client):
    w("sys/class/power_supply/ACAD/online", 1)
    w(f"{BATTERY}/capacity", 9)
    assert _quiet(client, 0.8) == []
    client.post("/api/alerts", json={"items": {"battery_low": {"enabled": False}}})     # switched off first: a reading between the two would alert
    w("sys/class/power_supply/ACAD/online", 0)
    assert _quiet(client, 0.8) == []


def test_stability_off_alert_only_on_a_change(client):
    client.post("/api/stability", json={"enabled": True})
    time.sleep(0.5)
    client.post("/api/stability", json={"enabled": False})
    assert len(_wait_for(client, "stability_off")) == 1


def test_alerts_respect_the_switches(client):
    client.post("/api/alerts", json={"enabled": False})
    w(CPU_TEMP, 99000)
    assert _quiet(client, 1.0) == []


def test_clear_recent_alerts(client):
    write_config(alerts_recent=[{"id": "x1", "kind": "cpu_hot", "title": "Hot", "body": "", "critical": True, "ts": time.time()}])
    assert client.get("/api/alerts").get_json()["recent"][0]["id"] == "x1"
    assert client.delete("/api/alerts/recent").status_code == 200
    assert client.get("/api/alerts").get_json()["recent"] == []

