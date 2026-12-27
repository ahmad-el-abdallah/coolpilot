"""The Displays page on Hyprland: what is connected, how a layout is checked, what is written into monitors.lua, keep / revert, and what is remembered.
The other desktops (Sway, KDE, X11, GNOME) are in their own files; the arithmetic of positions is tested on its own (backend/tests/test_monitors.py,
service/tests/layout_test.cpp). Plugging in and out is test_monitors_plug.py."""
import os
import time

import pytest

import faketree
from faketree import add_session, config, fake_hyprland, hypr_monitor, hypr_read, hypr_write, tool_calls

SERVICE_ENV = {"COOLPILOT_DISPLAY_CONFIRM_SECONDS": "3", "COOLPILOT_DISPLAY_SETTLE_SECONDS": "0.5"}
BEGIN = "-- BEGIN COOLPILOT MONITORS (managed by CoolPilot - edits only this block) --"
END = "-- END COOLPILOT MONITORS --"
CONF_BEGIN = "# BEGIN COOLPILOT MONITORS (managed by CoolPilot - edits only this block) #"
LUA = os.path.join(faketree.SESSION_HOME, ".config", "hypr", "monitors.lua")


@pytest.fixture
def hypr(client):
    fake_hyprland()
    yield
    client.post("/api/monitors/keep")   # a change waiting to be undone must not reach the next test


def lua():
    with open(LUA) as f:
        return f.read()


def by_name(reply):
    assert reply.status_code == 200, reply.get_json()
    return {m["name"]: m for m in reply.get_json()["monitors"]}


def arrange(client, *items, **extra):
    return client.post("/api/monitors/arrange", json={"monitors": list(items), **extra})


def project(client, mode, **extra):
    return client.post("/api/monitors/project", json={"mode": mode, **extra})


# ------------------------------------------------------------------ what is connected
def test_not_available_without_session(client):
    assert client.get("/api/monitors").get_json() == {"available": False, "monitors": []}
    assert arrange(client, {"name": "eDP-1"}).status_code == 400
    assert project(client, "extend").status_code == 400
    assert client.post("/api/monitors/keep").get_json() == {"available": False, "monitors": []}


def test_describe(client, hypr):
    reply = client.get("/api/monitors")
    body = reply.get_json()
    laptop, hdmi = by_name(reply)["eDP-1"], by_name(reply)["HDMI-A-1"]
    assert body["available"] is True and body["desktop"] == "Hyprland" and body["scaled"] is True and body["confirm_seconds"] is None
    assert [m["name"] for m in body["monitors"]] == ["eDP-1", "HDMI-A-1"]   # the laptop screen is number 1
    assert (laptop["number"], laptop["label"], laptop["primary"], laptop["internal"]) == (1, "Laptop screen", True, True)
    assert (hdmi["number"], hdmi["label"], hdmi["mode"], hdmi["internal"]) == (2, "WBT GOB24FHD75IPS", "1920x1080@60.00Hz", False)
    assert hdmi["available_modes"] == faketree.MODES and hdmi["description"] == "WBT GOB24FHD75IPS" and hdmi["mirror_of"] is None
    assert hdmi["scales"]["1920x1080"][:3] == [1.0, 1.25, 1.5] and hdmi["scales"]["1280x720"][0] == 1.0
    assert (laptop["x"], laptop["y"], laptop["scale"], laptop["transform"], laptop["disabled"]) == (1536, 0, 1.25, 0, False)
    assert (hdmi["width"], hdmi["height"], hdmi["refresh_rate"], hdmi["focused"]) == (1920, 1080, 60.001, True)


def test_the_stand_in_without_screens_is_no_monitor(client, hypr):
    state = hypr_read()
    state["monitors"].append(faketree._hypr_monitor(2, "FALLBACK", "", "", 0))
    hypr_write(state)
    assert "FALLBACK" not in by_name(client.get("/api/monitors"))


def test_a_name_with_odd_characters_is_no_monitor(client, hypr):
    state = hypr_read()
    state["monitors"].append(faketree._hypr_monitor(2, "bad name", "X", "Y", 0))
    hypr_write(state)
    assert set(by_name(client.get("/api/monitors"))) == {"eDP-1", "HDMI-A-1"}


# ------------------------------------------------------------------ no holes, no overlaps
def test_a_hole_between_scaled_displays_is_closed(client, hypr):
    """The old page counted a 1920 pixel screen at 125% as 1920 wide instead of 1536: the mouse couldn't cross the 384 pixels."""
    m = by_name(arrange(client, {"name": "HDMI-A-1", "x": -231, "y": 560, "primary": True}, {"name": "eDP-1", "x": 1689, "y": 0}))
    assert m["eDP-1"]["x"] - m["HDMI-A-1"]["x"] == 1536
    assert m["HDMI-A-1"]["y"] - m["eDP-1"]["y"] == 560


def test_a_new_scale_moves_the_neighbour_along(client, hypr):
    m = by_name(arrange(client, {"name": "HDMI-A-1", "scale": 1.0, "primary": True}))
    assert (m["HDMI-A-1"]["x"], m["eDP-1"]["x"]) == (0, 1920)


def test_a_scale_that_gives_no_whole_pixels_is_moved_to_one_that_does(client, hypr):
    m = by_name(arrange(client, {"name": "HDMI-A-1", "scale": 1.3}))
    assert m["HDMI-A-1"]["scale"] == 1.25


def test_scale_is_written_with_six_digits_at_most(client, hypr):
    arrange(client, {"name": "HDMI-A-1", "scale": 1.6666666666})
    assert "scale = 1.666667," in lua()


# ------------------------------------------------------------------ what gets written
def test_config_block(client, hypr):
    os.makedirs(os.path.dirname(LUA))
    with open(LUA, "w") as f:
        f.write("-- my own line\n")
    by_name(arrange(client, {"name": "HDMI-A-1", "mode": "1920x1080@74.97Hz", "primary": True}, {"name": "eDP-1", "transform": 1}))
    assert lua() == (
        "-- my own line\n\n" + BEGIN + "\n"
        'hl.monitor({ output = "HDMI-A-1", disabled = false, mode = "1920x1080@74.97", position = "0x0", scale = 1.25, transform = 0 })\n'
        'hl.config({ cursor = { default_monitor = "HDMI-A-1" } })\n'
        'hl.monitor({ output = "eDP-1", disabled = false, mode = "1920x1080@60.00", position = "1536x0", scale = 1.25, transform = 1 })\n'
        + END + "\n")
    by_name(arrange(client, {"name": "eDP-1", "transform": 0}))
    assert lua().count(BEGIN) == 1 and "transform = 1" not in lua()
    backups = [f for f in os.listdir(os.path.dirname(LUA)) if f.startswith("monitors.lua.bak.")]
    assert len(backups) == 1   # the user's own file, once
    with open(os.path.join(os.path.dirname(LUA), backups[0])) as f:
        assert f.read() == "-- my own line\n"


def test_no_backup_when_there_was_no_file(client, hypr):
    arrange(client, {"name": "eDP-1", "transform": 0})
    assert not [f for f in os.listdir(os.path.dirname(LUA)) if ".bak." in f]
    assert lua().startswith(BEGIN + "\n") and lua().endswith(END + "\n")


def test_older_hyprland_conf(client, hypr):
    folder = os.path.dirname(LUA)
    os.makedirs(folder)
    with open(os.path.join(folder, "hyprland.conf"), "w") as f:
        f.write("# mine\n")
    arrange(client, {"name": "HDMI-A-1", "primary": True}, {"name": "eDP-1", "enabled": False})
    with open(os.path.join(folder, "hyprland.conf")) as f:
        text = f.read()
    assert text == ("# mine\n\n" + CONF_BEGIN + "\n"
                    "monitor = HDMI-A-1, 1920x1080@60.00, 0x0, 1.25, transform, 0\n"
                    "cursor:default_monitor = HDMI-A-1\n"
                    "monitor = eDP-1, disable\n"
                    "# END COOLPILOT MONITORS #\n")
    assert not os.path.exists(LUA)


def test_a_config_that_never_loads_monitors_lua(client, hypr):
    main = os.path.join(os.path.dirname(LUA), "hyprland.lua")
    os.makedirs(os.path.dirname(LUA))
    with open(main, "w") as f:
        f.write("-- nothing loaded here\n")
    arrange(client, {"name": "eDP-1", "transform": 0})
    with open(main) as f:
        assert BEGIN in f.read()
    assert not os.path.exists(LUA)


def test_a_config_that_loads_monitors_lua(client, hypr):
    main = os.path.join(os.path.dirname(LUA), "hyprland.lua")
    os.makedirs(os.path.dirname(LUA))
    with open(main, "w") as f:
        f.write('require("hypr.monitors")\n')
    arrange(client, {"name": "eDP-1", "transform": 0})
    with open(main) as f:
        assert f.read() == 'require("hypr.monitors")\n'
    assert BEGIN in lua()


def test_rolls_back_on_a_config_error(client, hypr):
    os.makedirs(os.path.dirname(LUA))
    with open(LUA, "w") as f:
        f.write("-- my own monitors.lua\n")
    state = hypr_read()
    state["error"] = "Config error: bad syntax"
    hypr_write(state)
    reply = arrange(client, {"name": "eDP-1", "scale": 1.0})
    assert reply.status_code == 400 and "restored" in reply.get_json()["error"]
    assert "Config error: bad syntax" in reply.get_json()["error"] and "monitors.lua" in reply.get_json()["error"]
    assert lua() == "-- my own monitors.lua\n"
    assert tool_calls("hyprctl").count("reload") >= 2   # for the block, and again for the old file


def test_an_error_that_was_there_before_is_not_ours(client, hypr):
    os.makedirs(os.path.dirname(LUA))
    with open(LUA, "w") as f:
        f.write(f"{BEGIN}\n{END}\n")   # an earlier block, and an error that the compositor already shows
    state = hypr_read()
    state["error"] = "Config error: from somewhere else"
    hypr_write(state)
    assert arrange(client, {"name": "eDP-1", "transform": 0}).status_code == 200


@pytest.mark.parametrize("item", [
    {"name": "DP-9"}, {"name": 'x" })'}, {"name": "eDP-1", "mirror_of": "DP-9"}, {"name": "eDP-1", "mirror_of": "eDP-1"},
    {"name": "eDP-1", "mode": "9999x9999@60"}, {"name": "eDP-1", "mode": "junk"}, {"name": "eDP-1", "transform": 7},
    {"name": "eDP-1", "transform": True}, {"name": "eDP-1", "transform": 1.5},
    {"name": "eDP-1", "scale": 99}, {"name": "eDP-1", "scale": 0.1}, {"name": "eDP-1", "x": "left"}, {"name": "eDP-1", "scale": "big"},
    {"name": 5}, {}, "eDP-1",
])
def test_rejects(client, hypr, item):
    assert arrange(client, item).status_code == 400
    assert not os.path.exists(LUA)


def test_rejects_an_empty_list(client, hypr):
    assert client.post("/api/monitors/arrange", json={"monitors": []}).status_code == 400
    assert client.post("/api/monitors/arrange", json={}).status_code == 400
    assert client.post("/api/monitors/arrange", json={"monitors": "eDP-1"}).status_code == 400


def test_a_scale_out_of_range_is_said_so(client, hypr):
    assert arrange(client, {"name": "eDP-1", "scale": 99}).get_json()["error"] == "scale out of range for eDP-1"
    assert arrange(client, {"name": "eDP-1", "x": "left"}).get_json()["error"] == "invalid position/scale for eDP-1"
    assert arrange(client, {"name": "DP-9"}).get_json()["error"] == "unknown monitor 'DP-9'"
    assert arrange(client, {"name": "eDP-1", "mirror_of": "DP-9"}).get_json()["error"] == "unknown monitor to mirror 'DP-9'"


def test_one_display_has_to_stay_on(client, hypr):
    reply = arrange(client, {"name": "eDP-1", "enabled": False}, {"name": "HDMI-A-1", "enabled": False})
    assert reply.status_code == 400 and "stay on" in reply.get_json()["error"]


def test_omarchys_saved_choice_gives_way(client, hypr):
    """Omarchy loads its own choices after monitors.lua, so they would win over what was just chosen here."""
    state = os.path.join(faketree.SESSION_HOME, ".local", "state", "omarchy")
    os.makedirs(os.path.join(state, "toggles", "hypr"))
    os.makedirs(os.path.join(state, "monitors"))
    off = os.path.join(state, "toggles", "hypr", "internal-monitor-disable.lua")
    mirror = os.path.join(state, "toggles", "hypr", "internal-monitor-mirror.lua")
    for p in (off, mirror):
        with open(p, "w") as f:
            f.write('hl.monitor({ output = "eDP-1", disabled = true })')
    settings = os.path.join(state, "monitors", "settings")
    with open(settings, "w") as f:
        f.write("\t0x0\t2\t\tWBT GOB24FHD75IPS\n\t0x0\t2\t\tSome other monitor\n")
    by_name(project(client, "extend"))
    assert not os.path.exists(off) and not os.path.exists(mirror)
    with open(settings) as f:
        assert f.read() == "\t0x0\t2\t\tSome other monitor\n"


def test_omarchys_files_are_left_alone_in_an_older_config(client, hypr):
    folder = os.path.dirname(LUA)
    os.makedirs(folder)
    with open(os.path.join(folder, "hyprland.conf"), "w") as f:
        f.write("# mine\n")
    off = os.path.join(faketree.SESSION_HOME, ".local", "state", "omarchy", "toggles", "hypr", "internal-monitor-disable.lua")
    os.makedirs(os.path.dirname(off))
    with open(off, "w") as f:
        f.write("x")
    arrange(client, {"name": "eDP-1", "transform": 0})
    assert os.path.exists(off)


# ------------------------------------------------------------------ duplicate, extend, only one
def test_duplicate_can_be_repeated_and_left(client, hypr):
    """Hyprland names the mirrored monitor by number; the page used to send that back and got "unknown monitor '1'"."""
    before = by_name(client.get("/api/monitors"))
    m = by_name(project(client, "duplicate"))
    assert m["HDMI-A-1"]["mirror_of"] == "eDP-1" and m["eDP-1"]["mirror_of"] is None
    assert 'mirror = "eDP-1"' in lua()
    m = by_name(arrange(client, *({"name": x["name"], "mirror_of": x["mirror_of"]} for x in m.values())))
    assert m["HDMI-A-1"]["mirror_of"] == "eDP-1"
    m = by_name(project(client, "extend"))
    assert {n: (x["x"], x["mirror_of"], x["disabled"]) for n, x in m.items()} == \
        {n: (x["x"], None, False) for n, x in before.items()}


def test_a_mirror_keeps_its_own_scale(client, hypr):
    by_name(arrange(client, {"name": "eDP-1", "scale": 1.0, "primary": True}))
    m = by_name(project(client, "duplicate"))
    assert m["HDMI-A-1"]["mirror_of"] == "eDP-1" and (m["eDP-1"]["scale"], m["HDMI-A-1"]["scale"]) == (1.0, 1.25)
    assert m["HDMI-A-1"]["x"] == m["eDP-1"]["x"] == 0   # a copy sits where what it copies is


def test_only_one_and_back(client, hypr):
    m = by_name(project(client, "only", name="external"))
    assert m["eDP-1"]["disabled"] and m["HDMI-A-1"]["primary"]
    assert "disabled = true" in lua() and 'mode = "disable"' not in lua()
    m = by_name(project(client, "extend"))
    assert not m["eDP-1"]["disabled"] and "disabled = false" in lua()
    m = by_name(project(client, "only", name="internal"))
    assert m["HDMI-A-1"]["disabled"] and m["eDP-1"]["primary"]
    assert by_name(project(client, "only", name="HDMI-A-1"))["eDP-1"]["disabled"]
    assert project(client, "only", name="DP-9").status_code == 400
    assert project(client, "sideways").status_code == 400
    assert project(client, "only").status_code == 400


def test_extend_after_only_one_goes_back_to_where_the_screens_were(client, hypr):
    """Extend remembers the last arrangement with every screen on, per set of monitors."""
    arrange(client, {"name": "HDMI-A-1", "x": 0, "y": 0, "primary": True}, {"name": "eDP-1", "x": 0, "y": 1080})
    placed = {n: (m["x"], m["y"]) for n, m in by_name(client.get("/api/monitors")).items()}
    assert placed["eDP-1"][1] > 0
    project(client, "duplicate")
    project(client, "only", name="external")
    m = by_name(project(client, "extend"))
    assert {n: (x["x"], x["y"]) for n, x in m.items()} == placed


def test_there_is_no_internal_screen_to_pick(client, hypr):
    hypr_write({**hypr_read(), "monitors": [m for m in hypr_read()["monitors"] if m["name"] == "HDMI-A-1"]})
    assert project(client, "only", name="internal").get_json()["error"] == "there is no laptop screen"
    hypr_write({**hypr_read(), "monitors": [faketree._hypr_monitor(1, "eDP-1", "A", "B", 0)]})
    assert project(client, "only", name="external").get_json()["error"] == "no external display is connected"


def test_duplicating_that_has_no_effect_is_undone_and_said(client, hypr):
    hypr_write({**hypr_read(), "mirroring": False})
    reply = project(client, "duplicate")
    assert reply.status_code == 400 and "previous setup" in reply.get_json()["error"] and "Hyprland" in reply.get_json()["error"]
    assert "mirror" not in lua().split(BEGIN)[1]
    assert by_name(client.get("/api/monitors"))["HDMI-A-1"]["mirror_of"] is None


# ------------------------------------------------------------------ what is remembered
def test_the_layout_is_remembered_for_this_set_of_monitors(client, hypr):
    arrange(client, {"name": "HDMI-A-1", "primary": True})
    saved = config()["displays"]
    assert saved["main"] == "HDMI-A-1" and set(saved) == {"main", "layouts", "extended"}
    (key, layout), = saved["layouts"].items()
    assert key == "HDMI-A-1=WBT GOB24FHD75IPS|eDP-1=AU Optronics B156"
    assert {m["name"]: m["primary"] for m in layout} == {"HDMI-A-1": True, "eDP-1": False}
    assert set(layout[0]) == {"name", "enabled", "x", "y", "mode", "scale", "transform", "primary", "mirror_of"}
    assert saved["extended"] == saved["layouts"]


def test_only_the_last_twenty_sets_are_kept(client, hypr):
    saved = {f"set{i:02d}": [] for i in range(25)}
    faketree.write_config(displays={"main": None, "layouts": saved, "extended": {}})
    arrange(client, {"name": "HDMI-A-1", "primary": True})
    layouts = config()["displays"]["layouts"]
    assert len(layouts) == 20 and "HDMI-A-1=WBT GOB24FHD75IPS|eDP-1=AU Optronics B156" in layouts


def test_the_main_display_is_the_one_chosen_before(client, hypr):
    """Hyprland has no main display of its own: it is what was chosen last (the cursor starts there)."""
    arrange(client, {"name": "HDMI-A-1", "primary": True})
    assert by_name(client.get("/api/monitors"))["HDMI-A-1"]["primary"]
    arrange(client, {"name": "eDP-1", "primary": True})
    m = by_name(client.get("/api/monitors"))
    assert m["eDP-1"]["primary"] and not m["HDMI-A-1"]["primary"]


# ------------------------------------------------------------------ keep these changes?
def test_undone_unless_kept(client, hypr):
    assert by_name(project(client, "duplicate", confirm=True))["HDMI-A-1"]["mirror_of"]
    body = client.get("/api/monitors").get_json()
    assert 0 <= body["confirm_seconds"] <= 3
    assert "displays" not in config()   # not remembered before it is kept
    time.sleep(3.8)
    assert by_name(client.get("/api/monitors"))["HDMI-A-1"]["mirror_of"] is None
    assert client.get("/api/monitors").get_json()["confirm_seconds"] is None
    by_name(project(client, "duplicate", confirm=True))
    assert client.post("/api/monitors/keep").get_json()["confirm_seconds"] is None
    time.sleep(3.8)
    assert by_name(client.get("/api/monitors"))["HDMI-A-1"]["mirror_of"] == "eDP-1"
    assert config()["displays"]["layouts"]


def test_revert_goes_back_past_two_unconfirmed_changes(client, hypr):
    project(client, "duplicate", confirm=True)
    project(client, "only", name="eDP-1", confirm=True)
    m = by_name(client.post("/api/monitors/revert"))
    assert not m["HDMI-A-1"]["disabled"] and m["HDMI-A-1"]["mirror_of"] is None
    assert client.get("/api/monitors").get_json()["confirm_seconds"] is None


def test_a_change_after_a_kept_one_goes_back_to_the_kept_one(client, hypr):
    project(client, "duplicate", confirm=True)
    client.post("/api/monitors/keep")
    project(client, "only", name="eDP-1", confirm=True)
    m = by_name(client.post("/api/monitors/revert"))
    assert m["HDMI-A-1"]["mirror_of"] == "eDP-1" and not m["HDMI-A-1"]["disabled"]


def test_revert_and_keep_without_a_change_do_nothing(client, hypr):
    before = client.get("/api/monitors").get_json()
    assert client.post("/api/monitors/revert").get_json() == before
    assert client.post("/api/monitors/keep").get_json() == before
    assert tool_calls("hyprctl").count("reload") == 0


def test_a_change_without_confirm_is_remembered_at_once(client, hypr):
    project(client, "only", name="external")
    assert client.get("/api/monitors").get_json()["confirm_seconds"] is None
    assert config()["displays"]["layouts"]
