"""Agents panel options: whitelist and range checks, the widget lookup, and that changes go through
`omarchy bar set` as the desktop user (never a direct write of shell.json)."""
import json
import subprocess

import pytest

from coolpilot import agents_panel


def _write(tmp_path, entry):
    p = tmp_path / "shell.json"
    p.write_text(json.dumps({"bar": {"layout": {"right": [{"id": "omarchy.tray"}, entry]}}}))
    return str(p)


@pytest.fixture
def panel(tmp_path, monkeypatch):
    """A fake shell.json with the user's own widget, one fake desktop, and a recorder for omarchy calls."""
    monkeypatch.setattr(agents_panel, "SHELL_JSON", _write(tmp_path, {"id": "someone.agents", "rowFontSize": 18}))
    calls = []

    def fake_run(uid, rundir, cmd, extra_env=None, timeout=5, wait=True):
        calls.append((uid, cmd))
        assert extra_env and extra_env["OMARCHY_PATH"] and "/bin" in extra_env["PATH"]  # omarchy's scripts need both
        return subprocess.CompletedProcess(cmd, 0, "Set ok\n", "")

    monkeypatch.setattr(agents_panel, "sessions", lambda: [(1000, "/run/user/1000")])
    monkeypatch.setattr(agents_panel, "run_as_user", fake_run)
    return calls, tmp_path, monkeypatch


def test_state_shows_custom_and_default_values(panel):
    st = agents_panel.state()
    assert st["active"] and st["widget"] == "someone.agents"
    opts = {o["key"]: o for o in st["options"]}
    assert opts["rowFontSize"]["value"] == 18 and opts["rowFontSize"]["custom"]
    assert opts["percentFontSize"]["value"] == 15 and not opts["percentFontSize"]["custom"]
    assert all(p["enabled"] for p in st["providers"])


def test_stock_widget_is_not_active(panel):
    _, tmp_path, mp = panel
    mp.setattr(agents_panel, "SHELL_JSON", _write(tmp_path, {"id": "omarchy.agents"}))
    st = agents_panel.state()
    assert not st["active"] and "built-in" in st["reason"]
    with pytest.raises(agents_panel.AgentsPanelError):
        agents_panel.update({"options": {"rowFontSize": 16}})


def test_update_writes_each_key_through_omarchy_as_the_user(panel):
    calls, _, _ = panel
    agents_panel.update({"options": {"rowFontSize": 16, "percentBold": False, "percentColor": "#FF9E64"}})
    assert [(u, c[0], c[1:5], c[5], c[6:]) for u, c in calls] == [
        (1000, agents_panel.OMARCHY, ["bar", "set", "someone.agents", "rowFontSize"], "16", ["--json"]),
        (1000, agents_panel.OMARCHY, ["bar", "set", "someone.agents", "percentBold"], "false", ["--json"]),
        (1000, agents_panel.OMARCHY, ["bar", "set", "someone.agents", "percentColor"], '"#ff9e64"', ["--json"]),
    ]


@pytest.mark.parametrize("opts", [
    {"nope": 1},                      # not whitelisted
    {"rowFontSize": 99},              # above max
    {"rowFontSize": 2},               # below min
    {"rowFontSize": "big"},           # wrong type
    {"rowFontSize": True},            # bool is not a number
    {"rowFontSize": 12.5},            # not whole
    {"percentBold": 1},               # not a bool
    {"warnPercent": 10},              # below its own minimum
    {"barColor": "red"},              # not #rrggbb
    {"barColor": "#12345"},
])
def test_bad_values_are_rejected_and_nothing_is_written(panel, opts):
    calls, _, _ = panel
    with pytest.raises(ValueError):
        agents_panel.update({"options": {"rowFontSize": 16, **opts}})  # a good key alongside must not slip through
    assert calls == []


def test_clearing_writes_null(panel):
    calls, _, _ = panel
    agents_panel.update({"options": {"rowFontSize": None, "barColor": ""}})
    assert [c[5] for _, c in calls] == ["null", "null"]


def test_reset_clears_every_appearance_option_but_not_refresh(panel):
    calls, _, _ = panel
    agents_panel.update({"reset": True})
    keys = {c[4] for _, c in calls}
    assert "rowFontSize" in keys and "warnColor" in keys and "refreshIntervalSec" not in keys
    assert all(c[5] == "null" for _, c in calls)


def test_providers_are_merged_into_one_write(panel):
    calls, tmp_path, mp = panel
    mp.setattr(agents_panel, "SHELL_JSON",
               _write(tmp_path, {"id": "someone.agents", "providers": {"claude": {"enabled": True}, "codex": {"enabled": False}}}))
    agents_panel.update({"providers": {"openrouter": False, "codex": True}})
    assert len(calls) == 1 and calls[0][1][4] == "providers"
    assert json.loads(calls[0][1][5]) == {"claude": {"enabled": True}, "codex": {"enabled": True},
                                          "openrouter": {"enabled": False}}
    with pytest.raises(ValueError):
        agents_panel.update({"providers": {"notanagent": True}})


def test_no_desktop_session_is_a_clear_error(panel):
    _, _, mp = panel
    mp.setattr(agents_panel, "sessions", lambda: [])
    with pytest.raises(agents_panel.AgentsPanelError, match="desktop"):
        agents_panel.update({"options": {"rowFontSize": 16}})


def test_omarchy_failure_is_reported(panel):
    _, _, mp = panel
    mp.setattr(agents_panel, "run_as_user", lambda *a, **k: subprocess.CompletedProcess(a, 1, "", "boom\n"))
    with pytest.raises(agents_panel.AgentsPanelError, match="boom"):
        agents_panel.update({"options": {"rowFontSize": 16}})


def test_http_routes(panel, client):
    assert client.get("/api/agents-panel").get_json()["widget"] == "someone.agents"
    assert client.post("/api/agents-panel", json={"options": {"rowFontSize": 500}}).status_code == 400
    assert client.post("/api/agents-panel", json={"options": {"rowFontSize": 16}}).status_code == 200
    panel[2].setattr(agents_panel, "SHELL_JSON", "/nonexistent")
    assert client.post("/api/agents-panel", json={"options": {"rowFontSize": 16}}).status_code == 409
