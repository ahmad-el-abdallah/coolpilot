"""The Displays page: arrangement arithmetic, the Hyprland backend on a pretend Hyprland, keep / revert, plugging in and out."""
import json
import re
import time

import pytest
from conftest import RunResult

from coolpilot.desktop import display_layout, monitors, session
from coolpilot.desktop.display_backends import gnome_displays, hyprland_displays, kde_displays, sway_displays, x11_displays

MODES = ["1920x1080@60.00Hz", "1920x1080@74.97Hz", "1280x720@60.00Hz"]


class PretendHyprland:
    """Reads monitors.lua on reload and answers hyprctl like the real one, with its quirks."""
    def __init__(self, home):
        self.path = home / ".config" / "hypr" / "monitors.lua"
        self.error = ""
        self.mirroring_works = True
        self.monitors = [self.monitor(0, "HDMI-A-1", "WBT", "GOB24FHD75IPS", 0), self.monitor(1, "eDP-1", "AU Optronics", "B156", 1536)]

    @staticmethod
    def monitor(number, name, make, model, x):
        return {"id": number, "name": name, "description": f"{make} {model}", "make": make, "model": model, "width": 1920, "height": 1080,
                "refreshRate": 60.001, "x": x, "y": 0, "scale": 1.25, "transform": 0, "focused": number == 0, "disabled": False,
                "mirrorOf": "none", "availableModes": MODES}

    def reload(self):
        for m in self.monitors:
            m["mirrorOf"] = "none"
        for args in re.findall(r"^hl\.monitor\(\{(.*)\}\)$", self.path.read_text() if self.path.exists() else "", re.MULTILINE):
            rule = dict(re.findall(r'(\w+) = "?([^",]+?)"?(?:,| $)', args))
            m = next((m for m in self.monitors if m["name"] == rule["output"]), None)
            if m is None:
                continue
            if "disabled" in rule:
                m["disabled"] = rule["disabled"] == "true"
            if m["disabled"]:
                continue
            w, h, rate = display_layout.parse_mode(rule["mode"])
            x, y = re.match(r"(-?\d+)x(-?\d+)", rule["position"]).groups()
            m.update(width=w, height=h, refreshRate=rate, x=int(x), y=int(y), scale=float(rule["scale"]), transform=int(rule["transform"]))
            if "mirror" in rule and self.mirroring_works:
                m["mirrorOf"] = str(next(o["id"] for o in self.monitors if o["name"] == rule["mirror"]))  # a number, not a name

    def run(self, uid, rundir, cmd, **kw):
        if cmd == ["hyprctl", "-j", "monitors", "all"]:
            return RunResult(stdout=json.dumps(self.monitors))
        if cmd == ["hyprctl", "configerrors"]:
            return RunResult(stdout=self.error if self.path.exists() and "COOLPILOT" in self.path.read_text() else "")
        if cmd == ["hyprctl", "reload"]:
            self.reload()
            return RunResult()
        return RunResult(returncode=1)

    def unplug(self, name):
        self.monitors = [m for m in self.monitors if m["name"] != name]


@pytest.fixture
def hypr(monkeypatch, tmp_path):
    (tmp_path / "run" / "hypr" / "sig1").mkdir(parents=True)
    home = tmp_path / "home"
    home.mkdir()
    fake = PretendHyprland(home)
    monkeypatch.setattr(session, "sessions", lambda: [(1000, str(tmp_path / "run"))])
    monkeypatch.setattr(session, "run_as_user", fake.run)
    monkeypatch.setattr(hyprland_displays.pwd, "getpwuid", lambda uid: type("P", (), {"pw_dir": str(home), "pw_gid": 1000})())
    monkeypatch.setattr(monitors, "SETTLE_SECONDS", 0)
    fake.home = home
    yield fake
    monitors._forget_pending()


def by_name(reply):
    assert reply.status_code == 200, reply.get_json()
    return {m["name"]: m for m in reply.get_json()["monitors"]}


def arrange(client, *items, **extra):
    return client.post("/api/monitors/arrange", json={"monitors": list(items), **extra})


def project(client, mode, **extra):
    return client.post("/api/monitors/project", json={"mode": mode, **extra})


# ------------------------------------------------------------------ what is connected
def test_not_available_without_session(client, monkeypatch):
    monkeypatch.setattr(session, "sessions", lambda: [])
    assert client.get("/api/monitors").get_json() == {"available": False, "monitors": []}
    assert arrange(client, {"name": "eDP-1"}).status_code == 400
    assert project(client, "extend").status_code == 400


def test_describe(client, hypr):
    reply = client.get("/api/monitors")
    laptop, hdmi = by_name(reply)["eDP-1"], by_name(reply)["HDMI-A-1"]
    assert reply.get_json()["desktop"] == "Hyprland" and reply.get_json()["confirm_seconds"] is None
    assert (laptop["number"], laptop["label"], laptop["primary"]) == (1, "Laptop screen", True)
    assert (hdmi["number"], hdmi["label"], hdmi["mode"]) == (2, "WBT GOB24FHD75IPS", "1920x1080@60.00Hz")
    assert hdmi["scales"]["1920x1080"][:3] == [1.0, 1.25, 1.5]


def test_the_stand_in_without_screens_is_no_monitor(client, hypr):
    hypr.monitors.append(hypr.monitor(2, "FALLBACK", "", "", 0))
    assert "FALLBACK" not in by_name(client.get("/api/monitors"))


# ------------------------------------------------------------------ no holes, no overlaps
def test_a_hole_between_scaled_displays_is_closed(client, hypr):
    """The old page counted a 1920 pixel screen at 125% as 1920 wide instead of 1536: the mouse couldn't cross the 384 pixels."""
    m = by_name(arrange(client, {"name": "HDMI-A-1", "x": -231, "y": 560, "primary": True}, {"name": "eDP-1", "x": 1689, "y": 0}))
    assert m["eDP-1"]["x"] - m["HDMI-A-1"]["x"] == 1536
    assert m["HDMI-A-1"]["y"] - m["eDP-1"]["y"] == 560


def test_a_new_scale_moves_the_neighbour_along(client, hypr):
    m = by_name(arrange(client, {"name": "HDMI-A-1", "scale": 1.0, "primary": True}))
    assert (m["HDMI-A-1"]["x"], m["eDP-1"]["x"]) == (0, 1920)


@pytest.mark.parametrize("boxes", [
    {"a": [0, 0, 1536, 864], "b": [0, 0, 1536, 864]},                                    # on top of each other
    {"a": [0, 0, 1536, 864], "b": [5000, 3000, 1920, 1080]},                             # far away, diagonally
    {"a": [0, 0, 1920, 1080], "b": [-1000, 50, 1080, 1920], "c": [100, 900, 800, 600]},  # partly over each other
    {"a": [0, 0, 1000, 1000], "b": [1000, 0, 1000, 1000], "c": [2500, 0, 1000, 1000], "d": [2500, 0, 500, 500]},
])
def test_settle_touches_without_overlap(boxes):
    done = display_layout.settle(boxes, "a")
    assert min(b[0] for b in done.values()) == 0 and min(b[1] for b in done.values()) == 0
    reached, todo = {"a"}, True
    for n in done:
        assert not any(display_layout._collide(done[n], done[o]) for o in done if o != n)
    while todo:
        todo = {n for n in done if n not in reached and any(display_layout._touch(done[n], done[r]) for r in reached)}
        reached |= todo
    assert reached == set(done)


def test_scales_divide_the_screen_into_whole_pixels():
    assert [round(s, 3) for s in display_layout.scales(1920, 1080)] == [1.0, 1.25, 1.5, 1.667, 2.0]
    for w, h in ((1920, 1080), (2560, 1440), (3840, 2160), (2880, 1800), (1366, 768)):
        for s in display_layout.scales(w, h):
            assert abs(w / s - round(w / s)) < 1e-6 and abs(h / s - round(h / s)) < 1e-6


# ------------------------------------------------------------------ what gets written
def test_config_block(client, hypr):
    hypr.path.parent.mkdir(parents=True)
    hypr.path.write_text("-- my own line\n")
    by_name(arrange(client, {"name": "HDMI-A-1", "mode": "1920x1080@74.97Hz", "primary": True}, {"name": "eDP-1", "transform": 1}))
    text = hypr.path.read_text()
    assert text.startswith("-- my own line\n") and hyprland_displays.BEGIN in text and hyprland_displays.END in text
    assert text.index('output = "HDMI-A-1"') < text.index('output = "eDP-1"')  # the main display first
    assert 'mode = "1920x1080@74.97"' in text and "transform = 1" in text  # without the Hz
    assert 'default_monitor = "HDMI-A-1"' in text
    by_name(arrange(client, {"name": "eDP-1", "transform": 0}))
    assert hypr.path.read_text().count(hyprland_displays.BEGIN) == 1
    assert len(list(hypr.path.parent.glob("monitors.lua.bak.*"))) == 1  # the user's own file, once


def test_older_hyprland_conf(client, hypr):
    folder = hypr.path.parent
    folder.mkdir(parents=True)
    (folder / "hyprland.conf").write_text("# mine\n")
    assert hyprland_displays.config_file(type("S", (), {"uid": 1000})()) == (str(folder / "hyprland.conf"), False)
    assert hyprland_displays.conf_lines([item("a", primary=True), item("b", mirror_of="a"), item("c", enabled=False)]) == (
        "monitor = a, 1920x1080@60.00, 0x0, 1.0, transform, 0\ncursor:default_monitor = a\n"
        "monitor = b, 1920x1080@60.00, 0x0, 1.0, transform, 0, mirror, a\nmonitor = c, disable\n")


def test_a_config_that_never_loads_monitors_lua(client, hypr):
    main = hypr.path.parent / "hyprland.lua"
    main.parent.mkdir(parents=True)
    main.write_text("-- nothing loaded here\n")
    assert hyprland_displays.config_file(type("S", (), {"uid": 1000})()) == (str(main), True)
    main.write_text('require("hypr.monitors")\n')
    assert hyprland_displays.config_file(type("S", (), {"uid": 1000})()) == (str(hypr.path), True)


def test_rolls_back_on_a_config_error(client, hypr):
    hypr.path.parent.mkdir(parents=True)
    hypr.path.write_text("-- my own monitors.lua\n")
    hypr.error = "Config error: bad syntax"
    reply = arrange(client, {"name": "eDP-1", "scale": 1.0})
    assert reply.status_code == 400 and "restored" in reply.get_json()["error"]
    assert hypr.path.read_text() == "-- my own monitors.lua\n"


@pytest.mark.parametrize("item", [
    {"name": "DP-9"}, {"name": 'x" })'}, {"name": "eDP-1", "mirror_of": "DP-9"}, {"name": "eDP-1", "mirror_of": "eDP-1"},
    {"name": "eDP-1", "mode": "9999x9999@60"}, {"name": "eDP-1", "mode": "junk"}, {"name": "eDP-1", "transform": 7},
    {"name": "eDP-1", "scale": 99}, {"name": "eDP-1", "scale": float("nan")}, {"name": "eDP-1", "x": "left"}, "eDP-1",
])
def test_rejects(client, hypr, item):
    assert arrange(client, item).status_code == 400
    assert not hypr.path.exists()


def test_one_display_has_to_stay_on(client, hypr):
    reply = arrange(client, {"name": "eDP-1", "enabled": False}, {"name": "HDMI-A-1", "enabled": False})
    assert reply.status_code == 400 and "stay on" in reply.get_json()["error"]


def test_omarchys_saved_choice_gives_way(client, hypr):
    """Omarchy loads its own choices after monitors.lua, so they would win over what was just chosen here."""
    state = hypr.home / ".local" / "state" / "omarchy"
    (state / "toggles" / "hypr").mkdir(parents=True)
    (state / "monitors").mkdir()
    off = state / "toggles" / "hypr" / "internal-monitor-disable.lua"
    off.write_text('hl.monitor({ output = "eDP-1", disabled = true })')
    settings = state / "monitors" / "settings"
    settings.write_text("\t0x0\t2\t\tWBT GOB24FHD75IPS\n\t0x0\t2\t\tSome other monitor\n")
    by_name(project(client, "extend"))
    assert not off.exists() and settings.read_text() == "\t0x0\t2\t\tSome other monitor\n"


# ------------------------------------------------------------------ duplicate, extend, only one
def test_duplicate_can_be_repeated_and_left(client, hypr):
    """Hyprland names the mirrored monitor by number; the page used to send that back and got "unknown monitor '1'"."""
    before = by_name(client.get("/api/monitors"))
    m = by_name(project(client, "duplicate"))
    assert m["HDMI-A-1"]["mirror_of"] == "eDP-1" and m["eDP-1"]["mirror_of"] is None
    m = by_name(arrange(client, *({"name": x["name"], "mirror_of": x["mirror_of"]} for x in m.values())))
    assert m["HDMI-A-1"]["mirror_of"] == "eDP-1"
    m = by_name(project(client, "extend"))
    assert {n: (x["x"], x["mirror_of"], x["disabled"]) for n, x in m.items()} == \
        {n: (x["x"], None, False) for n, x in before.items()}


def test_only_one_and_back(client, hypr):
    m = by_name(project(client, "only", name="external"))
    assert m["eDP-1"]["disabled"] and m["HDMI-A-1"]["primary"]
    assert "disabled = true" in hypr.path.read_text() and 'mode = "disable"' not in hypr.path.read_text()
    m = by_name(project(client, "extend"))
    assert not m["eDP-1"]["disabled"] and "disabled = false" in hypr.path.read_text()
    assert project(client, "only", name="DP-9").status_code == 400
    assert project(client, "sideways").status_code == 400


def test_duplicating_that_has_no_effect_is_undone_and_said(client, hypr):
    hypr.mirroring_works = False
    reply = project(client, "duplicate")
    assert reply.status_code == 400 and "previous setup" in reply.get_json()["error"]
    assert "mirror" not in hypr.path.read_text().split(hyprland_displays.BEGIN)[1]


# ------------------------------------------------------------------ keep these changes?
def test_undone_unless_kept(client, hypr, monkeypatch):
    monkeypatch.setattr(monitors, "CONFIRM_SECONDS", 0.3)
    assert by_name(project(client, "duplicate", confirm=True))["HDMI-A-1"]["mirror_of"]
    time.sleep(0.8)
    assert by_name(client.get("/api/monitors"))["HDMI-A-1"]["mirror_of"] is None
    by_name(project(client, "duplicate", confirm=True))
    assert client.post("/api/monitors/keep").get_json()["confirm_seconds"] is None
    time.sleep(0.8)
    assert by_name(client.get("/api/monitors"))["HDMI-A-1"]["mirror_of"] == "eDP-1"


def test_revert_goes_back_past_two_unconfirmed_changes(client, hypr):
    project(client, "duplicate", confirm=True)
    project(client, "only", name="eDP-1", confirm=True)
    m = by_name(client.post("/api/monitors/revert"))
    assert not m["HDMI-A-1"]["disabled"] and m["HDMI-A-1"]["mirror_of"] is None


# ------------------------------------------------------------------ plugging in and out
def test_unplugging_the_only_display_turns_the_laptop_on(client, hypr):
    project(client, "only", name="external")
    both = list(hypr.monitors)
    hypr.unplug("HDMI-A-1")
    assert monitors.restore() is True
    assert not by_name(client.get("/api/monitors"))["eDP-1"]["disabled"]
    hypr.monitors = both  # plugged in again: as it was with both
    assert monitors.restore() is True
    assert by_name(client.get("/api/monitors"))["eDP-1"]["disabled"]
    assert monitors.restore() is False  # nothing left to do


def test_starting_the_service_leaves_a_working_setup_alone(client, hypr):
    project(client, "only", name="external")
    next(m for m in hypr.monitors if m["name"] == "eDP-1")["disabled"] = False  # changed with another tool since
    assert monitors.restore(rescue_only=True) is False


# ------------------------------------------------------------------ the other desktops (tried for real in containers)
def item(name, **k):
    return {"name": name, "enabled": True, "x": 0, "y": 0, "mode": "1920x1080@60.00Hz", "scale": 1.0, "transform": 0,
            "primary": False, "mirror_of": None, **k}


class Session:
    uid, rundir, env = 1000, "/run/user/1000", {}

    def __init__(self, answers):
        self.answers, self.ran = answers, []

    def run(self, cmd, **kw):
        self.ran.append(cmd)
        out = next((v for k, v in self.answers.items() if k in " ".join(cmd)), "")
        r = RunResult(stdout=out)
        r.stderr = ""
        return r

    def output(self, cmd):
        return self.run(cmd).stdout


GNOME = ("(uint32 7, [(('eDP-1', 'AUO', 'B156', '0x0'), [('1920x1080@60.050', 1920, 1080, 60.05, 1.0, [1.0, 1.25], "
         "{'is-current': <true>})], {'is-builtin': <true>, 'display-name': <'Built-in \"display\", true < 2'>}), "
         "(('HDMI-1', 'WBT', 'GOB', '0x1'), [('1920x1080@74.973', 1920, 1080, 74.973, 1.0, [1.0], @a{sv} {})], {})], "
         "[(0, 0, 1.25, uint32 0, true, [('eDP-1', 'AUO', 'B156', '0x0')], @a{sv} {})], {'layout-mode': <uint32 1>})\n")


def test_gnome():
    s = Session({"GetCurrentState": GNOME})
    laptop, hdmi = gnome_displays.read(s)
    assert laptop["scale"] == 1.25 and laptop["primary"] and laptop["description"] == 'Built-in "display", true < 2'
    assert hdmi["disabled"] and hdmi["available_modes"] == ["1920x1080@74.97Hz"]
    gnome_displays.apply(s, [item("eDP-1", mode="1920x1080@60.05Hz", scale=1.25, primary=True),
                             item("HDMI-1", mode="1920x1080@74.97Hz", mirror_of="eDP-1")])
    assert s.ran[-1][-2] == ("[(0, 0, 1.25, uint32 0, true, [('eDP-1', '1920x1080@60.050', @a{sv} {}), "
                             "('HDMI-1', '1920x1080@74.973', @a{sv} {})])]")
    assert "uint32 7" in s.ran[-1]


def test_kde():
    mode = {"id": "4", "size": {"width": 1920, "height": 1080}, "refreshRate": 60}
    out = {"connected": True, "enabled": True, "currentModeId": "4", "modes": [mode], "pos": {"x": 0, "y": 0}, "scale": 1, "rotation": 2}
    s = Session({"-j": json.dumps({"outputs": [{**out, "id": 1, "name": "eDP-1", "priority": 1},
                                               {**out, "id": 2, "name": "DP-1", "priority": 2, "replicationSource": 1}]})})
    laptop, copy = kde_displays.read(s)
    assert laptop["primary"] and laptop["transform"] == 1 and copy["mirror_of"] == "eDP-1" and not copy["primary"]
    kde_displays.apply(s, [item("eDP-1", primary=True), item("DP-1", enabled=False)])
    assert {"output.eDP-1.mode.4", "output.eDP-1.mirror.none", "output.DP-1.disable"} <= set(s.ran[-1])


def test_sway_counts_rotation_the_other_way():
    assert sway_displays.commands([item("eDP-1", transform=1, x=5), item("DP-1", enabled=False)]) == [
        "output eDP-1 enable mode 1920x1080@60.00Hz position 5 0 scale 1.0 transform 270", "output DP-1 disable"]


XRANDR = """Screen 0: minimum 320 x 200, current 3840 x 1080, maximum 16384 x 16384
eDP-1 connected primary 1920x1080+0+0 (normal left inverted right x axis y axis) 344mm x 194mm
   1920x1080     60.05*+ 144.00
   1280x720      60.00
HDMI-1 connected 1080x1920+1920+0 left (normal left inverted right x axis y axis) 520mm x 290mm
   1920x1080     74.97 + 60.00*   50.00
DP-1 disconnected (normal left inverted right x axis y axis)
   800x600       60.00
"""


def test_x11():
    s = Session({"--query": XRANDR})
    laptop, hdmi = x11_displays.read(s)
    assert laptop["primary"] and laptop["available_modes"] == ["1920x1080@60.05Hz", "1920x1080@144.00Hz", "1280x720@60.00Hz"]
    assert hdmi["transform"] == 1 and hdmi["refresh_rate"] == 60.0 and hdmi["x"] == 1920 and hdmi["mirror_of"] is None
    s = Session({"--query": XRANDR.replace("1080x1920+1920+0 left", "1920x1080+0+0")})
    assert x11_displays.read(s)[1]["mirror_of"] == "eDP-1"


def test_duplicate_at_a_shared_resolution():
    modes = {"a": ["2560x1440@60.00Hz", "1920x1080@60.00Hz"], "b": ["1920x1080@50.00Hz", "1920x1080@75.00Hz", "1280x720@60.00Hz"]}
    a, b = display_layout.with_common_modes([item("a", mode=modes["a"][0]), item("b", mirror_of="a")], modes)
    assert (a["mode"], b["mode"]) == ("1920x1080@60.00Hz", "1920x1080@60.00Hz")
    with pytest.raises(display_layout.LayoutError):
        display_layout.with_common_modes([item("a", mode="800x600@60.00Hz"), item("b", mirror_of="a")],
                                         {"a": ["800x600@60.00Hz"], "b": ["1920x1080@50.00Hz"]})
