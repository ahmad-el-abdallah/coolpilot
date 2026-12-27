"""The Displays page on GNOME: the D-Bus interface GNOME Settings uses, through gdbus. GNOME saves the arrangement per set of monitors and asks
"Keep these display settings?" itself."""
import pytest

from faketree import config, fake_gnome, fake_state_read, fake_state_write, tool_calls

SERVICE_ENV = {"COOLPILOT_DISPLAY_CONFIRM_SECONDS": "3", "COOLPILOT_DISPLAY_SETTLE_SECONDS": "0.5"}


@pytest.fixture
def gnome(client):
    fake_gnome()
    yield
    client.post("/api/monitors/keep")


def by_name(reply):
    assert reply.status_code == 200, reply.get_json()
    return {m["name"]: m for m in reply.get_json()["monitors"]}


def arrange(client, *items, **extra):
    return client.post("/api/monitors/arrange", json={"monitors": list(items), **extra})


def project(client, mode, **extra):
    return client.post("/api/monitors/project", json={"mode": mode, **extra})


def applied():
    return [c for c in tool_calls("gdbus") if "ApplyMonitorsConfig" in c]


def edit(change):
    state = fake_state_read("gdbus")
    change(state)
    fake_state_write("gdbus", state)


def test_describe(client, gnome):
    body = client.get("/api/monitors").get_json()
    m = by_name(client.get("/api/monitors"))
    laptop, hdmi = m["eDP-1"], m["HDMI-1"]
    assert body["desktop"] == "GNOME" and body["scaled"] is True
    assert laptop["description"] == 'Built-in "display", true < 2' and hdmi["description"] == "Don't panic"   # quotes, commas and < in a name
    assert (laptop["label"], laptop["primary"], hdmi["primary"], laptop["scale"], hdmi["x"]) == ("Laptop screen", True, False, 1.25, 1536)
    assert laptop["available_modes"] == ["1920x1080@60.05Hz", "1920x1080@74.97Hz", "1280x720@60.00Hz"] and laptop["mode"] == "1920x1080@60.05Hz"
    assert laptop["scales"] == {"1920x1080": [1.0, 1.25, 1.5], "1280x720": [1.0]}   # what GNOME itself offers
    assert (laptop["refresh_rate"], laptop["width"], laptop["mirror_of"], laptop["disabled"]) == (60.05, 1920, None, False)


def test_layout_mode_two_counts_real_pixels(client, gnome):
    edit(lambda s: s.update(layout_mode=2))
    assert client.get("/api/monitors").get_json()["scaled"] is False


def test_modes_that_cant_be_chosen_are_left_out(client, gnome):
    def change(state):
        modes = state["monitors"][0]["modes"]
        modes.append({"id": "2560x1440@59.900", "w": 2560, "h": 1440, "rate": 59.9, "preferred": 1.0, "scales": [1.0], "interlaced": True})
        modes.append({"id": "1920x1080@120.000", "w": 1920, "h": 1080, "rate": 120.0, "preferred": 1.0, "scales": [1.0], "variable": True})
    edit(change)
    assert by_name(client.get("/api/monitors"))["eDP-1"]["available_modes"] == ["1920x1080@60.05Hz", "1920x1080@74.97Hz", "1280x720@60.00Hz"]


def test_a_monitor_without_a_logical_monitor_is_off(client, gnome):
    edit(lambda s: s.update(logical=s["logical"][:1]))
    hdmi = by_name(client.get("/api/monitors"))["HDMI-1"]
    assert hdmi["disabled"] is True and hdmi["mirror_of"] is None


def test_a_copy_is_in_the_logical_monitor_of_what_it_copies(client, gnome):
    def change(state):
        state["logical"] = [{"x": 0, "y": 0, "scale": 1.0, "transform": 0, "primary": True, "monitors": ["eDP-1", "HDMI-1"]}]
    edit(change)
    m = by_name(client.get("/api/monitors"))
    assert m["HDMI-1"]["mirror_of"] == "eDP-1" and m["eDP-1"]["mirror_of"] is None and m["eDP-1"]["primary"] and not m["HDMI-1"]["primary"]


def test_the_call_to_apply(client, gnome):
    m = by_name(arrange(client, {"name": "HDMI-1", "primary": True, "mode": "1920x1080@74.97Hz", "scale": 1.5}, {"name": "eDP-1", "transform": 1}))
    assert applied() == [
        "call --session --dest org.gnome.Mutter.DisplayConfig --object-path /org/gnome/Mutter/DisplayConfig --method org.gnome.Mutter.DisplayConfig.ApplyMonitorsConfig "
        "uint32 7 uint32 2 [(864, 0, 1.5, uint32 0, true, [('HDMI-1', '1920x1080@74.973', @a{sv} {})]), "
        "(0, 0, 1.25, uint32 1, false, [('eDP-1', '1920x1080@60.050', @a{sv} {})])] @a{sv} {}"]
    assert (m["eDP-1"]["transform"], m["HDMI-1"]["scale"], m["HDMI-1"]["primary"], m["HDMI-1"]["refresh_rate"]) == (1, 1.5, True, 74.973)


def test_gnome_only_takes_the_scales_it_offers(client, gnome):
    m = by_name(arrange(client, {"name": "HDMI-1", "scale": 1.3}))
    assert m["HDMI-1"]["scale"] == 1.25


def test_duplicating_puts_both_in_one_logical_monitor(client, gnome):
    m = by_name(project(client, "duplicate"))
    assert m["HDMI-1"]["mirror_of"] == "eDP-1" and m["eDP-1"]["primary"]
    assert "[('eDP-1', '1920x1080@60.050', @a{sv} {}), ('HDMI-1', '1920x1080@60.050', @a{sv} {})]" in applied()[-1]
    assert applied()[-1].count("uint32 0, true") == 1   # one logical monitor, both screens in it


def test_duplicating_uses_one_shared_resolution(client, gnome):
    """GNOME shows one picture at one resolution: the copy runs at the fastest rate it has at the size of what it copies."""
    edit(lambda s: s["monitors"][1].update(
        modes=[{"id": "1920x1080@50.000", "w": 1920, "h": 1080, "rate": 50.0, "preferred": 1.0, "scales": [1.0, 1.25, 1.5]},
               {"id": "1280x720@60.000", "w": 1280, "h": 720, "rate": 60.0, "preferred": 1.0, "scales": [1.0]}], current="1920x1080@50.000"))
    m = by_name(project(client, "duplicate"))
    assert (m["eDP-1"]["mode"], m["HDMI-1"]["mode"], m["HDMI-1"]["mirror_of"]) == ("1920x1080@60.05Hz", "1920x1080@50.00Hz", "eDP-1")


def test_duplicating_with_no_resolution_in_common(client, gnome):
    edit(lambda s: s["monitors"][1].update(modes=[{"id": "800x600@60.000", "w": 800, "h": 600, "rate": 60.0, "preferred": 1.0, "scales": [1.0]}], current="800x600@60.000"))
    reply = project(client, "duplicate")
    assert reply.status_code == 400 and reply.get_json()["error"] == "these displays have no resolution in common, so they can't show the same picture"
    assert not applied()


def test_switching_one_off_leaves_it_out_of_the_call(client, gnome):
    m = by_name(project(client, "only", name="external"))
    assert m["eDP-1"]["disabled"] and m["HDMI-1"]["primary"]
    assert "eDP-1" not in applied()[-1].split("--method")[1]


def test_gnome_asks_to_keep_the_change_itself(client, gnome):
    """So no countdown of ours: the change counts as kept at once, and is remembered."""
    reply = project(client, "only", name="external", confirm=True)
    assert reply.status_code == 200 and reply.get_json()["confirm_seconds"] is None
    assert config()["displays"]["layouts"]


def test_gnome_saying_no(client, gnome):
    edit(lambda s: s.update(refuse="Logical monitors not adjacent"))
    reply = arrange(client, {"name": "eDP-1", "scale": 1.5})
    assert reply.status_code == 400 and reply.get_json()["error"] == "GNOME refused it: Logical monitors not adjacent"


def test_gnome_not_answering(client, gnome):
    edit(lambda s: s.update(silent=True))
    assert client.get("/api/monitors").get_json()["monitors"] == []
    reply = arrange(client, {"name": "eDP-1"})
    assert reply.status_code == 400 and reply.get_json()["error"] == "GNOME didn't say which displays are connected"
    assert not applied()


def test_the_service_does_not_put_anything_back_for_gnome(client, gnome):
    """GNOME restores each set of monitors itself."""
    project(client, "only", name="external")
    assert len(applied()) == 1
