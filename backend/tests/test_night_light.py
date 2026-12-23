"""Night light (Hyprland only)."""
from conftest import RunResult


def _nightlight_session(monkeypatch, tmp_path):
    from coolpilot.desktop import night_light, session
    rundir = tmp_path / "run"
    (rundir / "hypr" / "sig1").mkdir(parents=True, exist_ok=True)
    (rundir / "wayland-1").touch(exist_ok=True)
    home = tmp_path / "home"
    home.mkdir(exist_ok=True)
    monkeypatch.setattr(session, "sessions", lambda: [(1000, str(rundir))])
    monkeypatch.setattr(night_light.pwd, "getpwuid", lambda uid: type("P", (), {"pw_dir": str(home)})())
    return rundir, home


def _fake_hyprsunset(monkeypatch, running=False, temp=6500, stuck=0):
    """A minimal stateful fake of the hyprsunset daemon + its hyprctl IPC.
    `stuck` silently ignores that many `temperature <N>` sets first, simulating
    a freshly-started daemon re-applying its own default over us."""
    from coolpilot.desktop import night_light, session
    state = {"running": running, "temp": temp, "set_calls": 0, "kill_calls": 0, "launch_calls": 0}

    def fake_run_as_user(uid, rd, cmd, **kw):
        if cmd[:2] == ["setsid", "uwsm-app"]:
            state["launch_calls"] += 1
            state["running"] = True
            return None
        if cmd[0] == "hyprctl":
            if not state["running"]:
                return RunResult(returncode=3, stdout="")
            args = cmd[1:]
            if args[:2] == ["hyprsunset", "temperature"] and len(args) == 2:
                return RunResult(stdout=str(state["temp"]) if state["temp"] is not None else "")
            if args[:2] == ["hyprsunset", "temperature"] and len(args) == 3:
                state["set_calls"] += 1
                if state["set_calls"] > stuck:
                    state["temp"] = int(args[2])
                return RunResult()
            if args[:2] == ["hyprsunset", "identity"]:
                state["temp"] = None
                return RunResult()
        return RunResult(returncode=1)

    def fake_kill(uid):
        state["kill_calls"] += 1
        state["running"] = False

    monkeypatch.setattr(session, "run_as_user", fake_run_as_user)
    monkeypatch.setattr(night_light, "_daemon_running", lambda uid: state["running"])
    monkeypatch.setattr(night_light, "_kill_daemon", fake_kill)
    monkeypatch.setattr(night_light.time, "sleep", lambda s: None)
    return state


def test_nightlight_not_available_without_session(client, monkeypatch):
    from coolpilot.desktop import session
    monkeypatch.setattr(session, "sessions", lambda: [])
    d = client.get("/api/nightlight").get_json()
    assert d["available"] is False and d["daemon_running"] is False and d["live_temp"] is None
    assert d["mode"] == "off"
    assert client.post("/api/nightlight", json={"mode": "permanent", "permanent_temp": 4000}).status_code == 400


def test_nightlight_session_but_daemon_not_reachable(client, monkeypatch, tmp_path):
    from coolpilot.desktop import night_light
    _nightlight_session(monkeypatch, tmp_path)
    monkeypatch.setattr(night_light, "_daemon_running", lambda uid: False)
    d = client.get("/api/nightlight").get_json()
    assert d["available"] is True and d["daemon_running"] is False and d["live_temp"] is None


def test_nightlight_set_off_writes_single_identity_profile(client, monkeypatch, tmp_path):
    from coolpilot.desktop import night_light
    rundir, home = _nightlight_session(monkeypatch, tmp_path)
    state = _fake_hyprsunset(monkeypatch, running=False)

    r = client.post("/api/nightlight", json={"mode": "off"})
    assert r.status_code == 200
    text = (home / ".config" / "hypr" / "hyprsunset.conf").read_text()
    assert night_light.CONF_BEGIN in text and night_light.CONF_END in text
    assert "identity = true" in text
    assert state["launch_calls"] == 0  # off with nothing running shouldn't start the daemon
    from coolpilot.tuning import config_store
    assert config_store.config()["nightlight"]["mode"] == "off"


def test_nightlight_permanent_neutralizes_foreign_profile_and_leaves_rest_alone(client, monkeypatch, tmp_path):
    rundir, home = _nightlight_session(monkeypatch, tmp_path)
    _fake_hyprsunset(monkeypatch, running=False)
    conf = home / ".config" / "hypr" / "hyprsunset.conf"
    conf.parent.mkdir(parents=True, exist_ok=True)
    conf.write_text(
        "# a comment the user wrote\n"
        "profile {\n    time = 07:00\n    identity = true\n}\n"
    )

    r = client.post("/api/nightlight", json={"mode": "permanent", "permanent_temp": 4500})
    assert r.status_code == 200
    text = conf.read_text()
    assert "# a comment the user wrote" in text  # non-profile content untouched
    assert "# profile {" in text and "#     identity = true" in text  # foreign profile commented out
    assert "profile {\n    time = 00:00\n    temperature = 4500\n}" in text  # CoolPilot's own block, live
    assert any(p.name.startswith("hyprsunset.conf.bak.") for p in conf.parent.iterdir())


def test_nightlight_off_does_not_neutralize_foreign_profiles(client, monkeypatch, tmp_path):
    _nightlight_session(monkeypatch, tmp_path)
    _fake_hyprsunset(monkeypatch, running=False)
    from coolpilot.desktop import night_light
    conf_path = night_light._conf_path(1000)
    import os
    os.makedirs(os.path.dirname(conf_path), exist_ok=True)
    with open(conf_path, "w") as f:
        f.write("profile {\n    time = 07:00\n    identity = true\n}\n")

    client.post("/api/nightlight", json={"mode": "off"})
    with open(conf_path) as f:
        text = f.read()
    assert "profile {\n    time = 07:00\n    identity = true\n}" in text  # left exactly as-is


def test_nightlight_writes_and_removes_autostart(client, monkeypatch, tmp_path):
    from coolpilot.desktop import night_light
    rundir, home = _nightlight_session(monkeypatch, tmp_path)
    _fake_hyprsunset(monkeypatch, running=False)
    autostart = home / ".config" / "hypr" / "autostart.lua"

    client.post("/api/nightlight", json={"mode": "permanent", "permanent_temp": 4000})
    text = autostart.read_text()
    assert 'o.launch_on_start("hyprsunset")' in text
    assert night_light.AUTOSTART_BEGIN in text and night_light.AUTOSTART_END in text

    client.post("/api/nightlight", json={"mode": "off"})
    text = autostart.read_text()
    assert 'launch_on_start' not in text


def test_nightlight_set_permanent_starts_daemon_and_retries_until_it_sticks(client, monkeypatch, tmp_path):
    _nightlight_session(monkeypatch, tmp_path)
    state = _fake_hyprsunset(monkeypatch, running=False, stuck=3)

    r = client.post("/api/nightlight", json={"mode": "permanent", "permanent_temp": 3500})
    assert r.status_code == 200
    d = r.get_json()
    assert d["live_temp"] == 3500 and d["daemon_running"] is True
    assert state["launch_calls"] == 1
    assert state["set_calls"] > 3  # really retried past the stuck attempts


def test_nightlight_set_schedule_writes_two_profiles_and_restarts_on_change(client, monkeypatch, tmp_path):
    rundir, home = _nightlight_session(monkeypatch, tmp_path)
    state = _fake_hyprsunset(monkeypatch, running=True, temp=6500)

    body = {"mode": "schedule", "day_temp": 6000, "day_time": "08:00", "night_temp": 3000, "night_time": "21:00"}
    r = client.post("/api/nightlight", json=body)
    assert r.status_code == 200
    d = r.get_json()
    assert d["restarted"] is True
    assert state["kill_calls"] == 1 and state["launch_calls"] == 1
    text = (home / ".config" / "hypr" / "hyprsunset.conf").read_text()
    assert text.count("profile {") == 2
    assert "time = 08:00" in text and "temperature = 6000" in text
    assert "time = 21:00" in text and "temperature = 3000" in text
    assert text.index("08:00") < text.index("21:00")  # chronological order


def test_nightlight_set_schedule_no_restart_when_unchanged(client, monkeypatch, tmp_path):
    _nightlight_session(monkeypatch, tmp_path)
    state = _fake_hyprsunset(monkeypatch, running=True)
    body = {"mode": "schedule", "day_temp": 6000, "day_time": "08:00", "night_temp": 3000, "night_time": "21:00"}
    client.post("/api/nightlight", json=body)
    state["kill_calls"] = state["launch_calls"] = 0
    r = client.post("/api/nightlight", json=body)
    assert r.get_json()["restarted"] is False
    assert state["kill_calls"] == 0 and state["launch_calls"] == 0


def test_nightlight_permanent_temp_change_restarts_if_daemon_already_running(client, monkeypatch, tmp_path):
    """A running daemon only re-reads hyprsunset.conf at its own startup, so an
    unrestarted permanent-mode change would leave a stale "00:00" profile that
    re-fires at the next midnight, silently undoing the new temperature."""
    _nightlight_session(monkeypatch, tmp_path)
    state = _fake_hyprsunset(monkeypatch, running=True, temp=4200)
    client.post("/api/nightlight", json={"mode": "permanent", "permanent_temp": 4200})
    state["kill_calls"] = state["launch_calls"] = 0

    r = client.post("/api/nightlight", json={"mode": "permanent", "permanent_temp": 5000})
    d = r.get_json()
    assert d["restarted"] is True
    assert state["kill_calls"] == 1 and state["launch_calls"] == 1
    assert d["live_temp"] == 5000


def test_nightlight_schedule_to_off_kills_the_daemon(client, monkeypatch, tmp_path):
    """Off must actually stop the daemon, not just push identity - otherwise the
    stale schedule it already loaded keeps auto-firing at its own times later."""
    _nightlight_session(monkeypatch, tmp_path)
    state = _fake_hyprsunset(monkeypatch, running=True)
    client.post("/api/nightlight", json={
        "mode": "schedule", "day_temp": 6000, "day_time": "08:00", "night_temp": 3000, "night_time": "21:00"})
    assert state["running"] is True
    state["kill_calls"] = 0

    r = client.post("/api/nightlight", json={"mode": "off"})
    assert r.get_json()["restarted"] is False
    assert state["kill_calls"] == 1
    assert state["running"] is False


def test_nightlight_validation_rejects_bad_input(client, monkeypatch, tmp_path):
    _nightlight_session(monkeypatch, tmp_path)
    _fake_hyprsunset(monkeypatch, running=True)
    assert client.post("/api/nightlight", json={"mode": "permanent", "permanent_temp": 500}).status_code == 400
    assert client.post("/api/nightlight", json={"mode": "permanent", "permanent_temp": 9000}).status_code == 400
    assert client.post("/api/nightlight", json={
        "mode": "schedule", "day_time": "25:99", "night_time": "20:00"}).status_code == 400
    assert client.post("/api/nightlight", json={
        "mode": "schedule", "day_time": "08:00", "night_time": "08:00"}).status_code == 400
    assert client.post("/api/nightlight", json={"mode": "nonsense"}).status_code == 400


def test_nightlight_enforce_at_boot_replays_saved_schedule(monkeypatch, tmp_path):
    from coolpilot.desktop import night_light, session
    from coolpilot.tuning import config_store
    _nightlight_session(monkeypatch, tmp_path)
    assert night_light.enforce() == {}  # nothing saved yet

    config_store.update_config(nightlight={
        "mode": "schedule", "permanent_temp": 4000,
        "day_temp": 6500, "day_time": "07:00", "night_temp": 4000, "night_time": "20:00"})
    monkeypatch.setattr(session, "sessions", lambda: [])
    assert night_light.enforce() == {"nightlight": "skipped: no Hyprland session"}

    rundir, home = _nightlight_session(monkeypatch, tmp_path)
    state = _fake_hyprsunset(monkeypatch, running=False)
    assert night_light.enforce() == {"nightlight": "ok"}
    assert state["launch_calls"] == 1
    assert state["kill_calls"] == 0  # a boot replay of unchanged config must never force a restart


def test_nightlight_no_session_rejects_post(client, monkeypatch):
    from coolpilot.desktop import session
    monkeypatch.setattr(session, "sessions", lambda: [])
    assert client.post("/api/nightlight", json={"mode": "permanent", "permanent_temp": 4000}).status_code == 400
