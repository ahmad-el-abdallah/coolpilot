"""Workspaces (Hyprland only)."""
import json

from conftest import RunResult


LIVE_WORKSPACES = [
    {"id": 1, "name": "1", "monitor": "HDMI-A-1"},
    {"id": 2, "name": "2", "monitor": "eDP-1"},
]


LIVE_CLIENTS = [
    {"address": "0x565217983a00", "workspace": {"id": 1, "name": "1"}, "class": "foot", "title": "term", "floating": False},
    {"address": "0x5652165c25e0", "workspace": {"id": 1, "name": "1"}, "class": "brave", "title": "web", "floating": False},
]


LIVE_MONITORS_WS = [
    {"name": "HDMI-A-1", "focused": True, "activeWorkspace": {"id": 1, "name": "1"}},
    {"name": "eDP-1", "focused": False, "activeWorkspace": {"id": 2, "name": "2"}},
]


def _workspaces_session(monkeypatch, tmp_path):
    from coolpilot.desktop import session
    rundir = tmp_path / "run"
    (rundir / "hypr" / "sig1").mkdir(parents=True)
    monkeypatch.setattr(session, "sessions", lambda: [(1000, str(rundir))])
    return rundir


def _fake_ws_run(cmd, **kw):
    if cmd[:3] == ["hyprctl", "-j", "workspaces"]:
        return RunResult(stdout=json.dumps(LIVE_WORKSPACES))
    if cmd[:3] == ["hyprctl", "-j", "clients"]:
        return RunResult(stdout=json.dumps(LIVE_CLIENTS))
    if cmd[:3] == ["hyprctl", "-j", "monitors"]:
        return RunResult(stdout=json.dumps(LIVE_MONITORS_WS))
    return RunResult(returncode=1)


def test_workspaces_not_available_without_session(client, monkeypatch):
    from coolpilot.desktop import session
    monkeypatch.setattr(session, "sessions", lambda: [])
    assert client.get("/api/workspaces").get_json() == {"available": False, "workspaces": []}
    assert client.post("/api/workspaces/switch", json={"workspace": 1}).status_code == 400
    assert client.post("/api/workspaces/move", json={"address": "0x1", "workspace": 1}).status_code == 400


def test_workspaces_describe_returns_ten_fixed_slots(client, monkeypatch, tmp_path):
    from coolpilot.desktop import session
    _workspaces_session(monkeypatch, tmp_path)
    monkeypatch.setattr(session, "run_as_user", lambda uid, rd, cmd, **kw: _fake_ws_run(cmd))

    d = client.get("/api/workspaces").get_json()
    assert d["available"] is True
    assert [w["id"] for w in d["workspaces"]] == list(range(1, 11))
    ws1 = d["workspaces"][0]
    assert ws1["monitor"] == "HDMI-A-1" and ws1["active"] is True and len(ws1["windows"]) == 2
    ws2 = d["workspaces"][1]
    assert ws2["active"] is False
    ws3 = d["workspaces"][2]
    assert ws3["monitor"] is None and ws3["windows"] == []


def test_workspaces_switch_dispatches_expected_command(client, monkeypatch, tmp_path):
    from coolpilot.desktop import session
    _workspaces_session(monkeypatch, tmp_path)
    calls = []

    def fake_run(uid, rd, cmd, **kw):
        calls.append(cmd)
        if cmd == ["hyprctl", "dispatch", 'hl.dsp.focus({workspace="3"})']:
            return RunResult()
        return _fake_ws_run(cmd)
    monkeypatch.setattr(session, "run_as_user", fake_run)

    assert client.post("/api/workspaces/switch", json={"workspace": 3}).status_code == 200
    assert ["hyprctl", "dispatch", 'hl.dsp.focus({workspace="3"})'] in calls
    assert client.post("/api/workspaces/switch", json={"workspace": 0}).status_code == 400
    assert client.post("/api/workspaces/switch", json={"workspace": 11}).status_code == 400
    assert client.post("/api/workspaces/switch", json={"workspace": "x"}).status_code == 400


def test_workspaces_move_defaults_to_silent(client, monkeypatch, tmp_path):
    from coolpilot.desktop import session
    _workspaces_session(monkeypatch, tmp_path)
    calls = []

    def fake_run(uid, rd, cmd, **kw):
        calls.append(cmd)
        if cmd[:2] == ["hyprctl", "dispatch"] and "hl.dsp.window.move" in cmd[2]:
            return RunResult()
        return _fake_ws_run(cmd)
    monkeypatch.setattr(session, "run_as_user", fake_run)

    r = client.post("/api/workspaces/move", json={"address": "0x565217983a00", "workspace": 5})
    assert r.status_code == 200
    assert ["hyprctl", "dispatch",
            'hl.dsp.window.move({workspace="5", follow=false, window="address:0x565217983a00"})'] in calls

    calls.clear()
    r = client.post("/api/workspaces/move",
                    json={"address": "0x565217983a00", "workspace": 5, "follow": True})
    assert r.status_code == 200
    assert ["hyprctl", "dispatch",
            'hl.dsp.window.move({workspace="5", follow=true, window="address:0x565217983a00"})'] in calls


def test_workspaces_move_rejects_bad_address(client, monkeypatch, tmp_path):
    from coolpilot.desktop import session
    _workspaces_session(monkeypatch, tmp_path)
    monkeypatch.setattr(session, "run_as_user", lambda uid, rd, cmd, **kw: _fake_ws_run(cmd))
    r = client.post("/api/workspaces/move", json={"address": "not-an-address", "workspace": 1})
    assert r.status_code == 400 and "invalid window address" in r.get_json()["error"]
