"""The recorder, crash history and the repair report."""
from conftest import CRASH_BOOT


NOW_BOOT = "11111111222233334444555555555555"


def _fake_boots(monkeypatch, crash_end):
    from coolpilot.monitoring import crash_diagnostics
    boots = [
        {"index": 0, "boot_id": NOW_BOOT, "start": crash_end + 60, "end": crash_end + 600, "ending": "running", "minutes": 9},
        {"index": -1, "boot_id": CRASH_BOOT, "start": crash_end - 1800, "end": crash_end, "ending": "crash", "minutes": 30},
        {"index": -2, "boot_id": "b" * 32, "start": crash_end - 9000, "end": crash_end - 5000, "ending": "clean", "minutes": 66},
    ]
    monkeypatch.setattr(crash_diagnostics, "crash_history", lambda limit=30: boots)
    return boots


def _row(ts, boot, **kw):
    base = {"ts": ts, "boot": boot, "cpu_temp": 60.0, "cpu_mhz": 2500, "cpu_usage": 50.0, "load1": 4.0,
            "gpu_temp": 50.0, "gpu_w": 10.0, "gpu_state": "active", "ssd_temp": 40.0, "ram_temp": 45.0,
            "fan1": 2800, "fan2": 2700, "bat_w": 30.0, "bat_v": 15.0, "bat_pct": 80, "ac": 0,
            "profile": "quiet", "stability": 1}
    base.update(kw)
    return base


def test_blackbox_sample_reads_the_machine(client):
    from coolpilot.monitoring import blackbox
    sampler = blackbox.Sampler()
    s = sampler.sample()
    assert s["boot"] == NOW_BOOT and s["cpu_temp"] == 55.0
    assert s["fan1"] == 2800 and s["bat_w"] == 20.0 and s["ac"] == 0
    assert s["profile"] == "balanced" and s["stability"] == 0
    assert not any(k.startswith("pcie") for k in s)
    con = blackbox.connect()
    blackbox.record(con, s)
    assert con.execute("SELECT COUNT(*) FROM samples").fetchone()[0] == 1


def test_blackbox_keeps_last_two_minutes_of_a_crash(client, monkeypatch):
    import time
    from coolpilot.monitoring import blackbox
    end = time.time() - 3600
    _fake_boots(monkeypatch, end)
    con = blackbox.connect()
    for i in range(300):  # 10 minutes of the crashed session, every 2 s, getting hotter
        blackbox.record(con, _row(end - 600 + i * 2, CRASH_BOOT, cpu_temp=60 + i * 0.1))
    assert blackbox.capture_crashes(con) == 1
    assert blackbox.capture_crashes(con) == 0          # only once per crash
    d = client.get(f"/api/blackbox/crashes/{CRASH_BOOT}").get_json()
    assert 55 <= len(d["samples"]) <= 62                # the last CRASH_WINDOW seconds
    assert d["summary"]["cpu_temp_max"] == round(60 + 299 * 0.1, 1)
    assert d["summary"]["stability"] is True and "pcie_err_delta" not in d["summary"]
    ev = client.get("/api/blackbox/crashes").get_json()["crashes"]
    assert len(ev) == 1 and ev[0]["recorded"] and ev[0]["boot"] == CRASH_BOOT
    assert client.get("/api/blackbox/crashes/" + "c" * 32).status_code == 404
    assert client.get("/api/blackbox/crashes/../../etc").status_code in (404, 405)


def test_history_rollup_buckets_and_crash_markers(client, monkeypatch):
    import time
    from coolpilot.monitoring import blackbox
    now = time.time() // 60 * 60
    _fake_boots(monkeypatch, now - 1200)
    con = blackbox.connect()
    for i in range(600):  # 20 minutes
        blackbox.record(con, _row(now - 1200 + i * 2, NOW_BOOT, cpu_temp=50 + (i % 30)))
    blackbox.rollup(con, until=now)
    assert con.execute("SELECT COUNT(*) FROM minutes").fetchone()[0] == 20
    h = client.get("/api/history?range=6h").get_json()
    assert h["bucket"] == 60 and len(h["points"]) == 20
    p = h["points"][0]
    assert p["cpu_max"] == 79.0 and 60 < p["cpu"] < 70 and p["stab"] == 1
    assert [c["boot"] for c in h["crashes"]] == [CRASH_BOOT]
    assert client.get("/api/history?range=1y").status_code == 400


def test_blackbox_prune_and_toggle(client):
    import time
    from coolpilot.monitoring import blackbox
    con = blackbox.connect()
    blackbox.record(con, _row(time.time() - 10 * 86400, NOW_BOOT))
    blackbox.record(con, _row(time.time(), NOW_BOOT))
    blackbox.prune(con)
    assert con.execute("SELECT COUNT(*) FROM samples").fetchone()[0] == 1
    assert client.post("/api/blackbox", json={"enabled": False}).get_json()["enabled"] is False
    assert client.get("/api/blackbox").get_json()["samples"] == 1
    assert client.post("/api/blackbox/seen", json={"boot": "nope"}).status_code == 400
    assert client.post("/api/blackbox/seen", json={"boot": CRASH_BOOT}).get_json()["seen"] == CRASH_BOOT


def test_crash_history_dispatches_on_journalctl_presence(monkeypatch):
    """No journalctl on this init system (e.g. OpenRC) -> use the black box's
    own data instead of the (empty-anyway) journal-backed path, and vice versa."""
    from coolpilot.monitoring import blackbox, crash_diagnostics
    calls = {"blackbox": 0, "journal": 0}
    monkeypatch.setattr(blackbox, "boots_from_samples",
                        lambda limit=30: calls.__setitem__("blackbox", calls["blackbox"] + 1) or [])
    monkeypatch.setattr(crash_diagnostics, "_list_boots", lambda: calls.__setitem__("journal", calls["journal"] + 1) or [])

    monkeypatch.setattr(crash_diagnostics.shutil, "which", lambda name: None)
    crash_diagnostics.crash_history()
    assert calls == {"blackbox": 1, "journal": 0}

    monkeypatch.setattr(crash_diagnostics.shutil, "which", lambda name: "/usr/bin/journalctl")
    crash_diagnostics.crash_history()
    assert calls == {"blackbox": 1, "journal": 1}


def test_boots_from_samples_without_journalctl(client, monkeypatch):
    """The same boot/crash classification crash_diagnostics.crash_history() normally gets
    from journalctl, built instead from the black box's own minutes/samples
    and the clean-shutdown marker a SIGTERM handler writes."""
    import time
    from coolpilot.monitoring import blackbox, crash_diagnostics
    monkeypatch.setattr(crash_diagnostics.shutil, "which", lambda name: None)
    now = time.time() // 60 * 60
    CLEAN_BOOT = "c" * 32
    con = blackbox.connect()
    for i in range(3):
        blackbox.record(con, _row(now - 10000 + i * 2, CLEAN_BOOT))
    blackbox.rollup(con, until=now - 9000)
    blackbox.mark_clean_shutdown(CLEAN_BOOT, now - 9000)
    for i in range(3):
        blackbox.record(con, _row(now - 5000 + i * 2, CRASH_BOOT))  # no shutdown marker -> crash
    blackbox.rollup(con, until=now - 4000)
    blackbox.record(con, _row(now - 10, NOW_BOOT))  # still running, no rolled-up minute yet

    boots = crash_diagnostics.crash_history()
    assert [b["boot_id"] for b in boots] == [NOW_BOOT, CRASH_BOOT, CLEAN_BOOT]  # newest first
    by_id = {b["boot_id"]: b for b in boots}
    assert by_id[NOW_BOOT]["ending"] == "running" and by_id[NOW_BOOT]["index"] == 0
    assert by_id[CRASH_BOOT]["ending"] == "crash" and by_id[CRASH_BOOT]["index"] == -1
    assert by_id[CLEAN_BOOT]["ending"] == "clean" and by_id[CLEAN_BOOT]["index"] == -2


def test_boots_from_samples_empty_without_db(monkeypatch):
    from coolpilot.monitoring import blackbox, crash_diagnostics
    monkeypatch.setattr(crash_diagnostics.shutil, "which", lambda name: None)
    assert crash_diagnostics.crash_history() == []
    assert blackbox.boots_from_samples() == []


def test_machine_checks_falls_back_to_dmesg_without_journalctl(monkeypatch):
    from coolpilot.monitoring import repair_report

    def fake_run(cmd, **kw):
        class R:
            stdout = ""
        if cmd[0] == "journalctl":
            raise FileNotFoundError("no journalctl")
        if cmd[0] == "dmesg":
            r = R()
            r.stdout = "2026-01-01T00:00:00 kernel: [Hardware Error]: something bad\nordinary line\n"
            return r
        raise AssertionError(cmd)
    monkeypatch.setattr(repair_report.subprocess, "run", fake_run)
    out = repair_report._machine_checks(30)
    assert out == {"checked": True, "count": 1, "examples": [out["examples"][0]], "current_boot_only": True}


def test_repair_report(client, monkeypatch):
    import os
    import time
    from coolpilot.monitoring import blackbox, crash_diagnostics
    end = time.time() - 3600
    _fake_boots(monkeypatch, end)
    con = blackbox.connect()
    for i in range(60):
        blackbox.record(con, _row(end - 120 + i * 2, CRASH_BOOT))
    blackbox.capture_crashes(con)
    # a crash-test log that ended when the session crashed
    os.makedirs(crash_diagnostics.LOGS, exist_ok=True)
    start = time.localtime(end - 300)
    name = time.strftime("%Y%m%d-%H%M%S", start) + "-ram.log"
    with open(os.path.join(crash_diagnostics.LOGS, name), "w") as f:
        f.write("header\n" + time.strftime("%H:%M:%S", time.localtime(end - 5)) + ".0 ram 60\n")
    client.post("/api/report/symptoms", json={"symptoms": "Freezes when lifted under load."})
    r = client.get("/api/report").get_json()
    assert r["device"]["name"] == "ASUS TUF Gaming A15 FA507NVR" and r["device"]["serial"] == "TESTSERIAL123"
    assert r["symptoms"] == "Freezes when lifted under load."
    assert r["summary"]["crashes"] == 1 and r["summary"]["sessions"] == 2 and r["summary"]["recorded_crashes"] == 1
    assert r["crashes"][0]["summary"]["cpu_temp_max"] == 60.0
    assert "pcie" not in r
    assert [t["result"] for t in r["tests"]] == ["crashed"]
    assert r["machine_checks"]["checked"] is False       # no journalctl in the test sandbox
    # the owner can mark a session as an intentional power-off: it stops counting as a crash
    assert client.post("/api/report/exclude", json={"boot": "x"}).status_code == 400
    client.post("/api/report/exclude", json={"boot": CRASH_BOOT, "excluded": True})
    r = client.get("/api/report?days=14").get_json()
    assert r["summary"]["crashes"] == 0 and r["summary"]["excluded"] == 1 and r["crashes"] == []
    assert [t["result"] for t in r["tests"]] != ["crashed"]
    client.post("/api/report/exclude", json={"boot": CRASH_BOOT, "excluded": False})
    assert client.get("/api/report?days=14").get_json()["summary"]["crashes"] == 1
    assert client.get("/api/report?days=7").status_code == 400
    os.remove(os.path.join(crash_diagnostics.LOGS, name))


def test_restarting_the_service_does_not_hide_a_later_freeze(monkeypatch):
    import time
    from coolpilot.monitoring import blackbox, crash_diagnostics
    monkeypatch.setattr(crash_diagnostics.shutil, "which", lambda name: None)
    monkeypatch.setattr(blackbox.signal, "signal", lambda *a: None)
    now = time.time() // 60 * 60
    con = blackbox.connect()
    blackbox.record(con, _row(now - 5000, CRASH_BOOT))
    blackbox.rollup(con, until=now - 4000)
    monkeypatch.setattr(blackbox, "boot_id", lambda: CRASH_BOOT)
    blackbox.mark_clean_shutdown()           # rc-service coolpilot restart: stop...
    blackbox.install_shutdown_handler()      # ...and start again, then the laptop freezes
    monkeypatch.setattr(blackbox, "boot_id", lambda: NOW_BOOT)
    assert {b["boot_id"]: b["ending"] for b in crash_diagnostics.crash_history()}[CRASH_BOOT] == "crash"
