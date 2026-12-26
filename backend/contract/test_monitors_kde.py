"""The Displays page on KDE Plasma: kscreen-doctor does it, and Plasma remembers the arrangement itself."""
import pytest

from faketree import fake_kde, fake_state_read, fake_state_write, tool_calls

SERVICE_ENV = {"COOLPILOT_DISPLAY_CONFIRM_SECONDS": "3", "COOLPILOT_DISPLAY_SETTLE_SECONDS": "0.5"}


@pytest.fixture
def kde(client):
    fake_kde()
    yield
    client.post("/api/monitors/keep")


def by_name(reply):
    assert reply.status_code == 200, reply.get_json()
    return {m["name"]: m for m in reply.get_json()["monitors"]}


def arrange(client, *items, **extra):
    return client.post("/api/monitors/arrange", json={"monitors": list(items), **extra})


def project(client, mode, **extra):
    return client.post("/api/monitors/project", json={"mode": mode, **extra})


def calls():
    return [c for c in tool_calls("kscreen-doctor") if c != "-j"]


def test_describe(client, kde):
    body = client.get("/api/monitors").get_json()
    m = by_name(client.get("/api/monitors"))
    assert body["desktop"] == "KDE Plasma" and body["scaled"] is True
    assert (m["eDP-1"]["primary"], m["HDMI-A-1"]["primary"], m["eDP-1"]["label"], m["HDMI-A-1"]["label"]) == (True, False, "Laptop screen", "WBT GOB24FHD75IPS")
    assert m["HDMI-A-1"]["description"] == "WBT GOB24FHD75IPS" and m["eDP-1"]["description"] == "AUO B156"
    assert m["eDP-1"]["available_modes"] == ["1920x1080@60.05Hz", "1920x1080@74.97Hz", "1280x720@60.00Hz"]
    assert (m["eDP-1"]["mode"], m["HDMI-A-1"]["x"], m["eDP-1"]["transform"], m["eDP-1"]["mirror_of"]) == ("1920x1080@60.05Hz", 1920, 0, None)


def test_the_main_display_is_the_one_with_the_first_priority(client, kde):
    state = fake_state_read("kscreen-doctor")
    state["outputs"][0]["priority"], state["outputs"][1]["priority"] = 2, 1
    fake_state_write("kscreen-doctor", state)
    m = by_name(client.get("/api/monitors"))
    assert m["HDMI-A-1"]["primary"] and not m["eDP-1"]["primary"]


def test_a_monitor_that_is_not_connected_is_not_listed(client, kde):
    state = fake_state_read("kscreen-doctor")
    state["outputs"].append({**state["outputs"][0], "id": 3, "name": "DP-1", "connected": False})
    fake_state_write("kscreen-doctor", state)
    assert set(by_name(client.get("/api/monitors"))) == {"eDP-1", "HDMI-A-1"}


def test_one_kscreen_doctor_call_says_everything(client, kde):
    m = by_name(arrange(client, {"name": "HDMI-A-1", "primary": True, "mode": "1920x1080@74.97Hz", "scale": 1.25}, {"name": "eDP-1", "transform": 1}))
    assert calls() == [
        "output.HDMI-A-1.enable output.HDMI-A-1.mode.2 output.HDMI-A-1.position.1080,0 output.HDMI-A-1.scale.1.25 output.HDMI-A-1.rotation.none "
        "output.HDMI-A-1.mirror.none output.HDMI-A-1.priority.1 "
        "output.eDP-1.enable output.eDP-1.mode.1 output.eDP-1.position.0,0 output.eDP-1.scale.1.0 output.eDP-1.rotation.left "
        "output.eDP-1.mirror.none output.eDP-1.priority.2"]
    assert (m["eDP-1"]["transform"], m["HDMI-A-1"]["scale"], m["HDMI-A-1"]["primary"], m["eDP-1"]["primary"]) == (1, 1.25, True, False)


def test_switching_one_off_and_duplicating(client, kde):
    m = by_name(project(client, "only", name="external"))
    assert m["eDP-1"]["disabled"] and m["HDMI-A-1"]["primary"] and "output.eDP-1.disable" in calls()[-1].split()
    m = by_name(project(client, "extend"))
    assert not m["eDP-1"]["disabled"]
    m = by_name(project(client, "duplicate"))
    assert m["HDMI-A-1"]["mirror_of"] == "eDP-1" and "output.HDMI-A-1.mirror.eDP-1" in calls()[-1].split()
    assert not m["HDMI-A-1"]["primary"]


def test_plasma_saying_no(client, kde):
    state = fake_state_read("kscreen-doctor")
    state["refuse"] = "Setting the configuration failed"
    fake_state_write("kscreen-doctor", state)
    reply = arrange(client, {"name": "eDP-1", "scale": 1.25})
    assert reply.status_code == 400 and reply.get_json()["error"] == "Plasma refused it: Setting the configuration failed"


def test_nothing_is_put_back_by_the_service_when_a_monitor_comes_or_goes(client, kde):
    """Plasma remembers each set of monitors itself: its own change is the only one."""
    project(client, "only", name="external")
    assert len(calls()) == 1
