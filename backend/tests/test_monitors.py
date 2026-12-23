"""Monitor arrangement (Hyprland only)."""
import json

from conftest import RunResult


def _monitors_session(monkeypatch, tmp_path):
    from coolpilot.desktop import monitors, session
    rundir = tmp_path / "run"
    (rundir / "hypr" / "sig1").mkdir(parents=True)
    home = tmp_path / "home"
    home.mkdir()
    monkeypatch.setattr(session, "sessions", lambda: [(1000, str(rundir))])
    monkeypatch.setattr(monitors.pwd, "getpwuid", lambda uid: type("P", (), {"pw_dir": str(home)})())
    return rundir, home


LIVE_MONITORS = [
    {"name": "HDMI-A-1", "description": "WBT GOB24FHD75IPS", "width": 1920, "height": 1080,
     "refreshRate": 60.0, "x": 0, "y": 0, "scale": 1.25, "transform": 0, "focused": True,
     "disabled": False, "mirrorOf": "none", "availableModes": ["1920x1080@60.00Hz", "1920x1080@74.97Hz"]},
    {"name": "eDP-1", "description": "AU Optronics", "width": 1920, "height": 1080,
     "refreshRate": 60.061, "x": 1536, "y": 0, "scale": 1.25, "transform": 0, "focused": False,
     "disabled": False, "mirrorOf": "none", "availableModes": ["1920x1080@60.06Hz", "1920x1080@144.06Hz"]},
]


def test_monitors_not_available_without_session(client, monkeypatch):
    from coolpilot.desktop import session
    monkeypatch.setattr(session, "sessions", lambda: [])
    assert client.get("/api/monitors").get_json() == {"available": False, "monitors": []}
    assert client.post("/api/monitors/arrange", json={"monitors": []}).status_code == 400


def test_monitors_describe_hyprland(client, monkeypatch, tmp_path):
    from coolpilot.desktop import session
    _monitors_session(monkeypatch, tmp_path)

    def fake_run(uid, rd, cmd, **kw):
        if cmd[:3] == ["hyprctl", "-j", "monitors"]:
            return RunResult(stdout=json.dumps(LIVE_MONITORS))
        return RunResult(returncode=1)
    monkeypatch.setattr(session, "run_as_user", fake_run)

    d = client.get("/api/monitors").get_json()
    assert d["available"] is True and len(d["monitors"]) == 2
    hdmi = next(m for m in d["monitors"] if m["name"] == "HDMI-A-1")
    assert hdmi["width"] == 1920 and hdmi["x"] == 0 and hdmi["focused"] is True
    assert hdmi["mirror_of"] is None and hdmi["available_modes"][0] == "1920x1080@60.00Hz"


def test_monitors_arrange_roundtrip(client, monkeypatch, tmp_path):
    from coolpilot.desktop import monitors, session
    rundir, home = _monitors_session(monkeypatch, tmp_path)

    def fake_run(uid, rd, cmd, **kw):
        if cmd[:3] == ["hyprctl", "-j", "monitors"]:
            return RunResult(stdout=json.dumps(LIVE_MONITORS))
        if cmd == ["hyprctl", "configerrors"]:
            return RunResult(stdout="")
        if cmd == ["hyprctl", "reload"]:
            return RunResult()
        return RunResult(returncode=1)
    monkeypatch.setattr(session, "run_as_user", fake_run)

    layout = [
        {"name": "eDP-1", "enabled": True, "x": 0, "y": 0, "mode": "preferred",
         "scale": 1.0, "transform": 0, "primary": True},
        {"name": "HDMI-A-1", "enabled": True, "x": 1920, "y": 0, "mode": "1920x1080@60.00Hz",
         "scale": 1.25, "transform": 0, "primary": False},
    ]
    r = client.post("/api/monitors/arrange", json={"monitors": layout})
    assert r.status_code == 200
    text = (home / ".config" / "hypr" / "monitors.lua").read_text()
    assert monitors.BEGIN in text and monitors.END in text
    # primary (eDP-1) declared first
    assert text.index('output = "eDP-1"') < text.index('output = "HDMI-A-1"')
    assert 'mode = "1920x1080@60.00"' in text  # the Hz suffix is stripped
    assert 'position = "1920x0"' in text


def test_monitors_arrange_rejects_unknown_monitor(client, monkeypatch, tmp_path):
    from coolpilot.desktop import session
    _monitors_session(monkeypatch, tmp_path)
    monkeypatch.setattr(session, "run_as_user", lambda uid, rd, cmd, **kw: (
        RunResult(stdout=json.dumps(LIVE_MONITORS)) if cmd[:3] == ["hyprctl", "-j", "monitors"] else RunResult(returncode=1)))
    layout = [{"name": "DP-9", "enabled": True, "x": 0, "y": 0, "mode": "preferred", "scale": 1.0, "transform": 0}]
    r = client.post("/api/monitors/arrange", json={"monitors": layout})
    assert r.status_code == 400 and "unknown monitor" in r.get_json()["error"]


def test_monitors_arrange_rolls_back_on_new_configerror(client, monkeypatch, tmp_path):
    from coolpilot.desktop import session
    rundir, home = _monitors_session(monkeypatch, tmp_path)
    path = home / ".config" / "hypr" / "monitors.lua"
    path.parent.mkdir(parents=True, exist_ok=True)
    original = "-- my own monitors.lua\n"
    path.write_text(original)

    calls = {"n": 0}

    def fake_run(uid, rd, cmd, **kw):
        if cmd[:3] == ["hyprctl", "-j", "monitors"]:
            return RunResult(stdout=json.dumps(LIVE_MONITORS))
        if cmd == ["hyprctl", "configerrors"]:
            calls["n"] += 1
            return RunResult(stdout="" if calls["n"] == 1 else "Config error: bad syntax")
        if cmd == ["hyprctl", "reload"]:
            return RunResult()
        return RunResult(returncode=1)
    monkeypatch.setattr(session, "run_as_user", fake_run)

    layout = [{"name": "eDP-1", "enabled": True, "x": 0, "y": 0, "mode": "preferred", "scale": 1.0, "transform": 0}]
    r = client.post("/api/monitors/arrange", json={"monitors": layout})
    assert r.status_code == 400 and "restored" in r.get_json()["error"]
    assert path.read_text() == original


def test_monitors_arrange_mirror_writes_mirror_field(client, monkeypatch, tmp_path):
    from coolpilot.desktop import session
    rundir, home = _monitors_session(monkeypatch, tmp_path)

    def fake_run(uid, rd, cmd, **kw):
        if cmd[:3] == ["hyprctl", "-j", "monitors"]:
            return RunResult(stdout=json.dumps(LIVE_MONITORS))
        if cmd == ["hyprctl", "configerrors"]:
            return RunResult(stdout="")
        if cmd == ["hyprctl", "reload"]:
            return RunResult()
        return RunResult(returncode=1)
    monkeypatch.setattr(session, "run_as_user", fake_run)

    layout = [
        {"name": "eDP-1", "enabled": True, "x": 0, "y": 0, "mode": "preferred", "scale": 1.0, "transform": 0},
        {"name": "HDMI-A-1", "mirror_of": "eDP-1"},
    ]
    r = client.post("/api/monitors/arrange", json={"monitors": layout})
    assert r.status_code == 200
    text = (home / ".config" / "hypr" / "monitors.lua").read_text()
    assert 'mirror = "eDP-1"' in text


def test_monitors_arrange_disable_and_reenable(client, monkeypatch, tmp_path):
    """`mode = "disable"` (classic .conf syntax) is rejected by the Lua binding
    with "error applying field 'mode'" - confirmed live. Disabling needs its
    own `disabled = true` field, and re-enabling needs `disabled = false`
    written explicitly every time - Hyprland remembers the disabled state
    across calls that don't mention the field at all (also confirmed live)."""
    from coolpilot.desktop import session
    rundir, home = _monitors_session(monkeypatch, tmp_path)

    def fake_run(uid, rd, cmd, **kw):
        if cmd[:3] == ["hyprctl", "-j", "monitors"]:
            return RunResult(stdout=json.dumps(LIVE_MONITORS))
        if cmd == ["hyprctl", "configerrors"]:
            return RunResult(stdout="")
        if cmd == ["hyprctl", "reload"]:
            return RunResult()
        return RunResult(returncode=1)
    monkeypatch.setattr(session, "run_as_user", fake_run)

    layout = [
        {"name": "eDP-1", "enabled": True, "x": 0, "y": 0, "mode": "preferred", "scale": 1.0, "transform": 0},
        {"name": "HDMI-A-1", "enabled": False},
    ]
    r = client.post("/api/monitors/arrange", json={"monitors": layout})
    assert r.status_code == 200
    text = (home / ".config" / "hypr" / "monitors.lua").read_text()
    assert 'hl.monitor({ output = "HDMI-A-1", disabled = true })' in text
    assert 'mode = "disable"' not in text
    assert 'disabled = false' in text  # the enabled monitor's line states it explicitly

    layout[1] = {"name": "HDMI-A-1", "enabled": True, "x": 0, "y": 0, "mode": "preferred", "scale": 1.0, "transform": 0}
    r = client.post("/api/monitors/arrange", json={"monitors": layout})
    assert r.status_code == 200
    text = (home / ".config" / "hypr" / "monitors.lua").read_text()
    assert text.count("disabled = false") == 2  # both monitors now explicitly re-enabled


def test_monitors_arrange_without_session(client, monkeypatch):
    from coolpilot.desktop import session
    monkeypatch.setattr(session, "sessions", lambda: [])
    layout = [{"name": "eDP-1", "enabled": True, "x": 0, "y": 0, "mode": "preferred", "scale": 1.0, "transform": 0}]
    assert client.post("/api/monitors/arrange", json={"monitors": layout}).status_code == 400
