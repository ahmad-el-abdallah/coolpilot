"""Desktop alerts."""
import pytest

from conftest import CRASH_BOOT


@pytest.fixture
def shown(monkeypatch):
    """Capture alerts instead of showing them on a desktop."""
    from coolpilot.monitoring import alerts
    out = []
    monkeypatch.setattr(alerts, "_deliver_later", lambda a: out.append(a))
    return out


def test_alert_settings_roundtrip_and_validation(client):
    a = client.get("/api/alerts").get_json()
    assert a["enabled"] is True and {i["kind"] for i in a["items"]} == {"cpu_hot", "battery_low", "stability_off", "crash"}
    a = client.post("/api/alerts", json={"items": {"cpu_hot": {"threshold": 85}, "crash": {"enabled": False}}}).get_json()
    items = {i["kind"]: i for i in a["items"]}
    assert items["cpu_hot"]["threshold"] == 85 and items["crash"]["enabled"] is False
    assert client.post("/api/alerts", json={"enabled": False}).get_json()["enabled"] is False
    for bad in ({"items": {"cpu_hot": {"threshold": 200}}}, {"items": {"nope": {}}},
                {"items": {"crash": {"threshold": 5}}}, {"enabled": "yes"}):
        assert client.post("/api/alerts", json=bad).status_code == 400, bad


def test_cpu_hot_alert_needs_a_few_hot_readings_and_rearms(client, shown):
    from coolpilot.monitoring import alerts
    wt = alerts.Watcher()
    for i in range(2):
        wt.check({"cpu_temp": 95, "stability": 1}, now=1000 + i * 2)
    assert shown == []                                        # a short spike isn't enough
    wt.check({"cpu_temp": 95, "stability": 1}, now=1004)
    assert [a["kind"] for a in shown] == ["cpu_hot"] and shown[0]["critical"]
    for i in range(10):                                       # stays hot: no repeats
        wt.check({"cpu_temp": 96, "stability": 1}, now=1006 + i * 2)
    assert len(shown) == 1
    wt.check({"cpu_temp": 70, "stability": 1}, now=2000)      # cooled down...
    for i in range(3):                                        # ...and hot again after the cooldown
        wt.check({"cpu_temp": 95, "stability": 1}, now=2002 + i * 2)
    assert len(shown) == 2


def _bat(pct, ac=False):
    """A reading in the shape the black box Sampler really produces (flat bat_pct + ac)."""
    return {"bat_pct": pct, "ac": 1 if ac else 0, "stability": 1}


def test_battery_alert_reads_what_the_black_box_sampler_produces(client, shown, monkeypatch):
    """The watcher is fed Sampler.sample(), not sensors.snapshot(): guard the key names."""
    from coolpilot.monitoring import alerts, blackbox
    sample = blackbox.Sampler().sample()
    assert "bat_pct" in sample and "ac" in sample
    sample.update(bat_pct=12, ac=0)
    alerts.Watcher().check(sample, now=1000)
    assert [a["kind"] for a in shown] == ["battery_low"]


def test_battery_low_alert_once_per_discharge_and_rearms(client, shown):
    from coolpilot.monitoring import alerts
    client.post("/api/alerts", json={"items": {"battery_low": {"threshold": 25}}})
    wt = alerts.Watcher()
    wt.check(_bat(40), now=1000)
    wt.check(_bat(26), now=1002)
    assert shown == []                                         # still above the chosen level
    wt.check(_bat(25), now=1004)
    assert [a["kind"] for a in shown] == ["battery_low"] and shown[0]["critical"]
    for i, p in enumerate((24, 20, 18, 12)):                   # keeps draining: no repeats yet
        wt.check(_bat(p), now=1006 + i * 2)
    assert len(shown) == 1
    wt.check(_bat(10), now=1020)                               # still unplugged at 10%: final warning
    assert len(shown) == 2 and shown[1]["critical"] and "10%" in shown[1]["title"]
    wt.check(_bat(8), now=1022)                                # no repeats below 10%
    assert len(shown) == 2
    wt.check(_bat(8, ac=True), now=2000)                       # plugged in -> both re-armed
    wt.check(_bat(23), now=2002)                               # unplugged and low again
    assert len(shown) == 3


def test_battery_low_alert_is_critical_at_10_and_ignores_charger_and_no_battery(client, shown):
    from coolpilot.monitoring import alerts
    wt = alerts.Watcher()
    wt.check(_bat(12, ac=True), now=1000)                      # on the charger: quiet
    wt.check(_bat(9, ac=True), now=1002)
    wt.check({"stability": 1}, now=1004)                       # no battery at all: quiet
    wt.check({"bat_pct": None, "ac": 0, "stability": 1}, now=1006)
    assert shown == []
    wt.check(_bat(9), now=1008)
    assert len(shown) == 1 and shown[0]["critical"] and "9%" in shown[0]["title"]
    wt.check(_bat(8), now=1010)                                # already <=10% on first alert: no duplicate
    assert len(shown) == 1


def test_battery_alert_gets_through_omarchy_fullscreen(monkeypatch, tmp_path):
    from coolpilot.monitoring import alerts
    monkeypatch.setattr(alerts.shutil, "which", lambda t: f"/usr/bin/{t}")
    monkeypatch.setattr(alerts, "OMARCHY_SHELL", str(tmp_path))
    cmds = {c[0]: c for c in alerts._commands("Low", "Plug in", True, bypass_quiet=True)}
    assert cmds["notify-send"][2] == "notify-send"
    assert "notify-send" in cmds["gdbus"] and "CoolPilot" not in cmds["busctl"]
    assert alerts._commands("Hot", "x", True)[0][2] == "CoolPilot"
    monkeypatch.setattr(alerts, "OMARCHY_SHELL", str(tmp_path / "missing"))
    assert alerts._commands("Low", "Plug in", True, bypass_quiet=True)[0][2] == "CoolPilot"


def test_alert_commands_timeout_and_urgency(monkeypatch):
    from coolpilot.monitoring import alerts
    monkeypatch.setattr(alerts.shutil, "which", lambda t: f"/usr/bin/{t}")
    crit = {c[0]: c for c in alerts._commands("Low", "Plug in", True)}
    norm = {c[0]: c for c in alerts._commands("Info", "Hello", False)}
    assert ["-u", "critical", "-t", "0"] == crit["notify-send"][5:9]
    assert ["-u", "normal", "-t", str(alerts.SHOW_MS)] == norm["notify-send"][5:9]
    assert crit["gdbus"][-1] == "0" and norm["gdbus"][-1] == str(alerts.SHOW_MS)
    assert crit["busctl"][-1] == "0" and norm["busctl"][-1] == str(alerts.SHOW_MS)


def test_battery_low_threshold_validation_and_switch(client, shown):
    from coolpilot.monitoring import alerts
    for bad in (4, 51, "20", True):
        assert client.post("/api/alerts", json={"items": {"battery_low": {"threshold": bad}}}).status_code == 400, bad
    client.post("/api/alerts", json={"items": {"battery_low": {"enabled": False}}})
    alerts.Watcher().check(_bat(10), now=1000)
    assert shown == []


def test_stability_off_alert_only_on_a_change(client, shown):
    from coolpilot.monitoring import alerts
    wt = alerts.Watcher()
    wt.check({"stability": 0}, now=1000)                      # already off at startup: quiet
    wt.check({"stability": 1}, now=1002)
    wt.check({"stability": 0}, now=1004)
    assert [a["kind"] for a in shown] == ["stability_off"]


def test_alerts_respect_the_switches(client, shown):
    from coolpilot.monitoring import alerts
    client.post("/api/alerts", json={"items": {"stability_off": {"enabled": False}}})
    wt = alerts.Watcher()
    wt.check({"stability": 1}, now=1000)
    wt.check({"stability": 0}, now=1002)
    assert shown == []
    client.post("/api/alerts", json={"enabled": False, "items": {"stability_off": {"enabled": True}}})
    for i in range(5):
        wt.check({"cpu_temp": 99, "stability": i % 2}, now=2000 + i * 2)
    assert shown == []                                        # everything off


def test_crash_alert_once_per_crash(client, shown):
    import time
    from coolpilot.monitoring import alerts
    from coolpilot.tuning import config_store
    wt = alerts.Watcher()
    event = {"boot": CRASH_BOOT, "end": time.time() - 300}
    assert wt.crash(event)["kind"] == "crash"
    assert wt.crash(event) is None                             # not again after a restart of the service
    assert wt.crash({"boot": "c" * 32, "end": time.time() - 3 * 86400}) is None   # too old
    config_store.update_config(crash_seen="d" * 32)
    assert wt.crash({"boot": "d" * 32, "end": time.time()}) is None             # already looked at it
    assert client.get("/api/alerts").get_json()["recent"][0]["kind"] == "crash"


def test_alert_delivery_uses_each_users_session_bus(client, monkeypatch, tmp_path):
    import os
    from coolpilot.monitoring import alerts
    from coolpilot.desktop import session
    for uid in ("1000", "120"):                                # a user and a login-screen account
        (tmp_path / uid).mkdir()
        (tmp_path / uid / "bus").touch()
    monkeypatch.setattr(session, "RUN_USER", str(tmp_path))
    monkeypatch.setattr(os, "geteuid", lambda: 0)
    assert [u for u, _ in alerts.sessions()] == [1000]
    calls = []

    class Done:
        returncode = 0
    monkeypatch.setattr(alerts.shutil, "which", lambda t: f"/usr/bin/{t}" if t == "busctl" else None)
    monkeypatch.setattr(session.pwd, "getpwuid", lambda uid: type("P", (), {"pw_dir": "/home/u", "pw_gid": 1000})())
    monkeypatch.setattr(session.subprocess, "run", lambda cmd, **kw: calls.append((cmd, kw)) or Done())
    r = alerts.deliver("Title", "Body")
    assert r == {"sent": 1, "via": ["busctl"]}
    cmd, kw = calls[0]
    assert cmd[:3] == ["busctl", "--user", "call"] and "Title" in cmd
    assert kw["user"] == 1000 and kw["env"]["DBUS_SESSION_BUS_ADDRESS"] == f"unix:path={tmp_path}/1000/bus"
