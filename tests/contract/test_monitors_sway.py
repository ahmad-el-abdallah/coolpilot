"""The Displays page on Sway: swaymsg applies it live, a marked block in ~/.config/sway/config keeps it, wl-mirror duplicates."""
import os

import pytest

import faketree
from faketree import fake_sway, fake_script, fake_state_read, fake_state_write, tool_calls

SERVICE_ENV = {"COOLPILOT_DISPLAY_CONFIRM_SECONDS": "3", "COOLPILOT_DISPLAY_SETTLE_SECONDS": "0.5"}
BEGIN = "# BEGIN COOLPILOT DISPLAYS (managed by CoolPilot - edits only this block) #"
END = "# END COOLPILOT DISPLAYS #"
CONFIG = os.path.join(faketree.SESSION_HOME, ".config", "sway", "config")
MIRROR = "wl-mirror --title coolpilot-mirror --fullscreen-output HDMI-A-1 eDP-1"


@pytest.fixture
def sway(client):
    fake_sway()
    # an own config, so the system's /etc/sway/config of whoever runs the tests is never looked at
    os.makedirs(os.path.dirname(CONFIG))
    with open(CONFIG, "w") as f:
        f.write("# my sway\nset $mod Mod4\n")
    yield
    client.post("/api/monitors/keep")


def config():
    with open(CONFIG) as f:
        return f.read()


def by_name(reply):
    assert reply.status_code == 200, reply.get_json()
    return {m["name"]: m for m in reply.get_json()["monitors"]}


def arrange(client, *items, **extra):
    return client.post("/api/monitors/arrange", json={"monitors": list(items), **extra})


def project(client, mode, **extra):
    return client.post("/api/monitors/project", json={"mode": mode, **extra})


def test_describe(client, sway):
    body = client.get("/api/monitors").get_json()
    laptop, hdmi = by_name(client.get("/api/monitors"))["eDP-1"], by_name(client.get("/api/monitors"))["HDMI-A-1"]
    assert body["desktop"] == "Sway" and body["scaled"] is True
    assert (laptop["label"], laptop["primary"], laptop["description"]) == ("Laptop screen", True, "AU Optronics B156 0x0")
    assert hdmi["label"] == "WBT GOB24FHD75IPS" and hdmi["description"] == "WBT GOB24FHD75IPS SN1"
    assert laptop["available_modes"] == ["1920x1080@60.05Hz", "1920x1080@74.97Hz", "1280x720@60.00Hz"]
    assert (laptop["mode"], laptop["refresh_rate"], hdmi["x"], hdmi["scale"], hdmi["disabled"], hdmi["mirror_of"]) == ("1920x1080@60.05Hz", 60.05, 1920, 1.0, False, None)


def test_a_screen_that_is_off_is_disabled_and_has_no_mode_yet(client, sway):
    state = fake_state_read("swaymsg")
    state["outputs"][1]["active"] = False
    fake_state_write("swaymsg", state)
    hdmi = by_name(client.get("/api/monitors"))["HDMI-A-1"]
    assert hdmi["disabled"] is True and hdmi["mirror_of"] is None


def test_the_commands_and_the_block(client, sway):
    m = by_name(arrange(client, {"name": "HDMI-A-1", "primary": True, "mode": "1920x1080@74.97Hz", "scale": 1.25}, {"name": "eDP-1", "transform": 1}))
    commands = tool_calls("swaymsg")
    mine = [c for c in commands if c.startswith("output ")]
    assert mine[:2] == ["output HDMI-A-1 enable mode 1920x1080@74.97Hz position 1080 0 scale 1.25 transform normal",
                        "output eDP-1 enable mode 1920x1080@60.05Hz position 0 0 scale 1.0 transform 270"]   # Sway turns the other way round
    assert "focus output HDMI-A-1" in commands and commands.index("focus output HDMI-A-1") > commands.index(mine[1])
    assert (m["eDP-1"]["transform"], m["HDMI-A-1"]["scale"], m["HDMI-A-1"]["primary"]) == (1, 1.25, True)
    assert config() == ("# my sway\nset $mod Mod4\n\n" + BEGIN + "\n" + "\n".join(mine[:2]) + "\n" + END + "\n")
    backups = [f for f in os.listdir(os.path.dirname(CONFIG)) if f.startswith("config.bak.")]
    assert len(backups) == 1
    with open(os.path.join(os.path.dirname(CONFIG), backups[0])) as f:
        assert f.read() == "# my sway\nset $mod Mod4\n"
    arrange(client, {"name": "eDP-1", "transform": 0})
    assert config().count(BEGIN) == 1 and "transform 270" not in config()
    assert len([f for f in os.listdir(os.path.dirname(CONFIG)) if f.startswith("config.bak.")]) == 1


def test_a_display_is_turned_on_before_another_is_turned_off(client, sway):
    project(client, "only", name="external")
    mine = [c for c in tool_calls("swaymsg") if c.startswith("output ")]
    assert mine[0].startswith("output HDMI-A-1 enable") and mine[1] == "output eDP-1 disable"
    assert by_name(client.get("/api/monitors"))["eDP-1"]["disabled"]
    assert "output eDP-1 disable" in config()


def test_duplicating_needs_wl_mirror(client, sway):
    reply = project(client, "duplicate")
    assert reply.status_code == 400 and "wl-mirror" in reply.get_json()["error"]
    assert not [c for c in tool_calls("swaymsg") if c.startswith("output ")]


def test_duplicating_with_wl_mirror(client, sway):
    fake_script("wl-mirror", "sleep 0.1")
    fake_script("pkill", "exit 0")
    m = by_name(project(client, "duplicate"))
    assert m["HDMI-A-1"]["mirror_of"] == "eDP-1" and m["eDP-1"]["mirror_of"] is None   # read back from our own block
    assert tool_calls("wl-mirror") == ["--title coolpilot-mirror --fullscreen-output HDMI-A-1 eDP-1"]
    assert tool_calls("pkill")[0].endswith("-f wl-mirror --title coolpilot-mirror")
    assert any(c.startswith("output HDMI-A-1 enable") and "position 30000 30000" in c for c in tool_calls("swaymsg"))   # a copy keeps a place past the others
    assert f"exec {MIRROR}\n" in config()
    assert "focus output" not in "\n".join(tool_calls("swaymsg"))   # focus is for when nothing is mirrored
    m = by_name(project(client, "extend"))
    assert m["HDMI-A-1"]["mirror_of"] is None and "exec wl-mirror" not in config()


def test_sway_saying_no(client, sway):
    state = fake_state_read("swaymsg")
    state["refuse"] = "Invalid output"
    fake_state_write("swaymsg", state)
    reply = arrange(client, {"name": "eDP-1", "scale": 1.5})
    assert reply.status_code == 400 and reply.get_json()["error"] == "Sway refused it: Invalid output"
    assert BEGIN not in config()
