"""The Displays page on an X11 desktop with nothing of its own to ask (XFCE, i3, ...): xrandr. Positions count real pixels, and there is no scale."""
import pytest

from faketree import fake_state_read, fake_state_write, fake_x11, tool_calls

SERVICE_ENV = {"COOLPILOT_DISPLAY_CONFIRM_SECONDS": "3", "COOLPILOT_DISPLAY_SETTLE_SECONDS": "0.5"}


@pytest.fixture
def x11(client):
    fake_x11()
    yield
    client.post("/api/monitors/keep")


def by_name(reply):
    assert reply.status_code == 200, reply.get_json()
    return {m["name"]: m for m in reply.get_json()["monitors"]}


def arrange(client, *items, **extra):
    return client.post("/api/monitors/arrange", json={"monitors": list(items), **extra})


def project(client, mode, **extra):
    return client.post("/api/monitors/project", json={"mode": mode, **extra})


def changes():
    return [c for c in tool_calls("xrandr") if c != "--query"]


def test_describe(client, x11):
    body = client.get("/api/monitors").get_json()
    m = by_name(client.get("/api/monitors"))
    assert body["desktop"] == "X11" and body["scaled"] is False
    assert set(m) == {"eDP-1", "HDMI-1"}   # DP-1 isn't connected
    laptop, hdmi = m["eDP-1"], m["HDMI-1"]
    assert laptop["available_modes"] == ["1920x1080@60.05Hz", "1920x1080@144.00Hz", "1280x720@60.00Hz"]
    assert (laptop["primary"], laptop["mode"], laptop["description"], laptop["label"], laptop["scale"]) == (True, "1920x1080@60.05Hz", "eDP-1", "Laptop screen", 1.0)
    assert (hdmi["mode"], hdmi["x"], hdmi["refresh_rate"], hdmi["mirror_of"], hdmi["label"]) == ("1920x1080@60.00Hz", 1920, 60.0, None, "HDMI-1")
    assert hdmi["scales"] == {"1920x1080": [1.0], "1280x720": [1.0]}


def test_a_rotated_screen_and_two_screens_on_one_spot(client, x11):
    state = fake_state_read("xrandr")
    state["outputs"][1].update(rotate="left", x=1920)
    fake_state_write("xrandr", state)
    assert by_name(client.get("/api/monitors"))["HDMI-1"]["transform"] == 1
    state["outputs"][1].update(rotate="normal", x=0)
    fake_state_write("xrandr", state)
    assert by_name(client.get("/api/monitors"))["HDMI-1"]["mirror_of"] == "eDP-1"   # on the same spot: the same picture


def test_one_xrandr_command(client, x11):
    m = by_name(arrange(client, {"name": "HDMI-1", "primary": True, "mode": "1920x1080@74.97Hz"}, {"name": "eDP-1", "transform": 3}))
    assert changes() == ["--output HDMI-1 --mode 1920x1080 --rate 74.97 --pos 1080x0 --rotate normal --primary "
                         "--output eDP-1 --mode 1920x1080 --rate 60.05 --pos 0x0 --rotate right"]
    assert (m["eDP-1"]["transform"], m["HDMI-1"]["primary"], m["HDMI-1"]["refresh_rate"], m["eDP-1"]["x"]) == (3, True, 74.97, 0)


def test_a_rotated_screen_is_as_wide_as_it_is_high(client, x11):
    m = by_name(arrange(client, {"name": "eDP-1", "transform": 1, "primary": True}))
    assert (m["eDP-1"]["x"], m["HDMI-1"]["x"]) == (0, 1080)


def test_switching_one_off(client, x11):
    m = by_name(project(client, "only", name="internal"))
    assert m["HDMI-1"]["disabled"] and "--output HDMI-1 --off" in changes()[-1] and m["eDP-1"]["primary"]


def test_duplicating_uses_one_shared_resolution(client, x11):
    state = fake_state_read("xrandr")
    state["outputs"][1]["modes"] = [["1920x1080", ["60.00"]], ["1280x720", ["60.00"]]]
    state["outputs"][0]["modes"] = [["2560x1440", ["60.00"]], ["1920x1080", ["60.05"]]]
    state["outputs"][0].update(mode="2560x1440@60.00", size="2560x1440")
    fake_state_write("xrandr", state)
    m = by_name(project(client, "duplicate"))
    assert m["HDMI-1"]["mirror_of"] == "eDP-1" and (m["eDP-1"]["mode"], m["HDMI-1"]["mode"]) == ("1920x1080@60.05Hz", "1920x1080@60.00Hz")


def test_duplicating_with_no_resolution_in_common(client, x11):
    state = fake_state_read("xrandr")
    state["outputs"][1]["modes"] = [["800x600", ["60.00"]]]
    state["outputs"][1].update(mode="800x600@60.00", size="800x600")
    fake_state_write("xrandr", state)
    reply = project(client, "duplicate")
    assert reply.status_code == 400 and reply.get_json()["error"] == "these displays have no resolution in common, so they can't show the same picture"
    assert not changes()


def test_xrandr_saying_no(client, x11):
    state = fake_state_read("xrandr")
    state["refuse"] = "xrandr: cannot find crtc"
    fake_state_write("xrandr", state)
    reply = arrange(client, {"name": "eDP-1", "transform": 2})
    assert reply.status_code == 400 and reply.get_json()["error"] == "xrandr refused it: xrandr: cannot find crtc"


def test_nothing_is_found_without_a_program_that_has_a_display(client, x11):
    import shutil, os
    import faketree
    shutil.rmtree(os.path.join(faketree.ROOT, "proc", "4242"))
    assert client.get("/api/monitors").get_json() == {"available": False, "monitors": []}
