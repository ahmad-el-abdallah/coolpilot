"""Workspaces (Hyprland only): ten fixed slots, switching and moving windows with `hyprctl dispatch`."""
import json

import faketree
from faketree import add_session, fake_script, tool_calls

WORKSPACES = [{"id": 1, "name": "1", "monitor": "HDMI-A-1"}, {"id": 2, "name": "2", "monitor": "eDP-1"}]
CLIENTS = [
    {"address": "0x565217983a00", "workspace": {"id": 1, "name": "1"}, "class": "foot", "title": "term", "floating": False},
    {"address": "0x5652165c25e0", "workspace": {"id": 1, "name": "1"}, "class": "brave", "title": "web", "floating": False},
]
MONITORS = [{"name": "HDMI-A-1", "focused": True, "activeWorkspace": {"id": 1, "name": "1"}},
            {"name": "eDP-1", "focused": False, "activeWorkspace": {"id": 2, "name": "2"}}]


def hyprland(dispatch_ok=True):
    """A session with Hyprland and a fake hyprctl that answers the three JSON questions and the dispatches."""
    add_session()
    quote = lambda v: "'" + json.dumps(v).replace("'", "'\\''") + "'"
    return fake_script("hyprctl", f"""case "$1 $2" in
  '-j workspaces') printf '%s\\n' {quote(WORKSPACES)};;
  '-j clients') printf '%s\\n' {quote(CLIENTS)};;
  '-j monitors') printf '%s\\n' {quote(MONITORS)};;
  dispatch*) exit {0 if dispatch_ok else 1};;
  *) exit 1;;
esac""")


def test_workspaces_not_available_without_session(client):
    assert client.get("/api/workspaces").get_json() == {"available": False, "workspaces": []}
    assert client.post("/api/workspaces/switch", json={"workspace": 1}).status_code == 400
    assert client.post("/api/workspaces/move", json={"address": "0x1", "workspace": 1}).status_code == 400


def test_workspaces_describe_returns_ten_fixed_slots(client):
    hyprland()
    d = client.get("/api/workspaces").get_json()
    assert d["available"] is True
    assert [w["id"] for w in d["workspaces"]] == list(range(1, 11))
    ws1, ws2, ws3 = d["workspaces"][:3]
    assert ws1["monitor"] == "HDMI-A-1" and ws1["active"] is True and len(ws1["windows"]) == 2
    assert ws1["windows"][0] == {"address": "0x565217983a00", "title": "term", "class": "foot", "floating": False}
    assert ws2["active"] is False and ws2["monitor"] == "eDP-1" and ws2["windows"] == []
    assert ws3["monitor"] is None and ws3["windows"] == []


def test_workspaces_switch_dispatches_the_lua_expression(client):
    hyprland()
    assert client.post("/api/workspaces/switch", json={"workspace": 3}).status_code == 200
    assert 'dispatch hl.dsp.focus({workspace="3"})' in tool_calls("hyprctl")
    for bad in (0, 11, "x"):
        assert client.post("/api/workspaces/switch", json={"workspace": bad}).status_code == 400


def test_workspaces_move_stays_where_you_are_unless_asked(client):
    hyprland()
    r = client.post("/api/workspaces/move", json={"address": "0x565217983a00", "workspace": 5})
    assert r.status_code == 200
    assert 'dispatch hl.dsp.window.move({workspace="5", follow=false, window="address:0x565217983a00"})' in tool_calls("hyprctl")
    r = client.post("/api/workspaces/move", json={"address": "0x565217983a00", "workspace": 5, "follow": True})
    assert r.status_code == 200
    assert 'dispatch hl.dsp.window.move({workspace="5", follow=true, window="address:0x565217983a00"})' in tool_calls("hyprctl")


def test_workspaces_move_rejects_bad_input(client):
    hyprland()
    r = client.post("/api/workspaces/move", json={"address": "not-an-address", "workspace": 1})
    assert r.status_code == 400 and "invalid window address" in r.get_json()["error"]
    assert client.post("/api/workspaces/move", json={"address": "0x1", "workspace": 99}).status_code == 400
    assert not any(c.startswith("dispatch") for c in tool_calls("hyprctl"))


def test_a_failed_dispatch_is_an_error(client):
    hyprland(dispatch_ok=False)
    r = client.post("/api/workspaces/switch", json={"workspace": 2})
    assert r.status_code == 400 and r.get_json()["error"] == "hyprctl dispatch failed"
