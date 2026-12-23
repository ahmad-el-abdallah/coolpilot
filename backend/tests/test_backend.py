import pytest

from conftest import ARM, read


# ----------------------------------------------------------------- security
def test_missing_token_rejected(client):
    r = client.get("/api/settings", headers={"X-CoolPilot-Token": ""})
    assert r.status_code == 403


def test_wrong_token_rejected(client):
    r = client.post("/api/settings/charge_limit", json={"value": 80}, headers={"X-CoolPilot-Token": "nope"})
    assert r.status_code == 403
    assert read("sys/class/power_supply/BAT1/charge_control_end_threshold") == "100"


def test_foreign_host_rejected(client):
    r = client.get("/api/settings", headers={"Host": "evil.example:8787"})
    assert r.status_code == 403


def test_token_injected_into_page(client, tmp_path):
    import os
    dist = os.environ["COOLPILOT_DIST"]
    os.makedirs(dist, exist_ok=True)
    with open(f"{dist}/index.html", "w") as f:
        f.write("<html><head></head><body></body></html>")
    r = client.get("/", headers={"X-CoolPilot-Token": ""})
    assert r.status_code == 200
    assert b'name="coolpilot-token" content="test-token"' in r.data


# ----------------------------------------------------------------- settings
def test_settings_listed(client):
    data = {s["key"]: s for s in client.get("/api/settings").get_json()}
    assert data["platform_profile"]["value"] == "balanced"
    assert data["platform_profile"]["choices"] == ["quiet", "balanced", "performance"]
    assert data["cpu_max_mhz"]["max"] == 4553
    assert data["ppt_pl2"]["min"] == 35
    assert "custom" not in data["epp"]["choices"]
    assert data["screen_brightness"]["available"] is False


def test_set_platform_profile(client):
    r = client.post("/api/settings/platform_profile", json={"value": "quiet"})
    assert r.status_code == 200
    assert read("sys/firmware/acpi/platform_profile") == "quiet"


def test_set_max_freq_writes_all_cpus_in_khz(client):
    assert client.post("/api/settings/cpu_max_mhz", json={"value": 2500}).status_code == 200
    for c in range(2):
        assert read(f"sys/devices/system/cpu/cpu{c}/cpufreq/scaling_max_freq") == "2500000"


def test_boost_off_writes_global_and_per_cpu(client):
    assert client.post("/api/settings/cpu_boost", json={"value": False}).status_code == 200
    assert read("sys/devices/system/cpu/cpufreq/boost") == "0"
    assert read("sys/devices/system/cpu/cpu1/cpufreq/boost") == "0"


def test_out_of_range_rejected(client):
    r = client.post("/api/settings/ppt_pl1", json={"value": 200})
    assert r.status_code == 400 and "above maximum" in r.get_json()["error"]
    assert read(f"{ARM}/ppt_pl1_spl/current_value") == "80"
    assert client.post("/api/settings/charge_limit", json={"value": 5}).status_code == 400
    assert client.post("/api/settings/platform_profile", json={"value": "turbo"}).status_code == 400
    assert client.post("/api/settings/cpu_max_mhz", json={"value": "2500"}).status_code == 400


def test_unknown_setting_rejected(client):
    r = client.post("/api/settings/../../etc/passwd", json={"value": 1})
    assert r.status_code in (400, 404, 405)  # never reaches a write
    assert client.post("/api/settings/nope", json={"value": 1}).status_code == 400


# ----------------------------------------------------------------- fans
def test_fan_curve_roundtrip(client):
    pts = [[40, 0], [50, 30], [60, 60], [65, 90], [70, 120], [80, 160], [85, 200], [90, 255]]
    r = client.post("/api/fans/1", json={"points": pts})
    assert r.status_code == 200
    fan1 = r.get_json()["fans"][0]
    assert fan1["custom"] is True and fan1["points"] == pts
    assert read("sys/class/hwmon/hwmon9/pwm1_enable") == "1"


def test_fan_curve_validation(client):
    bad_order = [[40, 0], [30, 30]] + [[60 + i, 100] for i in range(6)]
    assert client.post("/api/fans/1", json={"points": bad_order}).status_code == 400
    decreasing = [[40 + i * 5, 200 - i * 10] for i in range(8)]
    assert client.post("/api/fans/1", json={"points": decreasing}).status_code == 400
    assert client.post("/api/fans/1", json={"points": [[40, 0]]}).status_code == 400
    assert client.post("/api/fans/7", json={"custom": True}).status_code == 400


# ----------------------------------------------------------------- keyboard RGB
def test_keyboard_rgb_roundtrip_and_reapplies_at_boot(client):
    r = client.post("/api/keyboard", json={"mode": "breathing", "rgb": [10, 20, 30], "speed": 1})
    assert r.status_code == 200
    body = r.get_json()
    assert body == {"available": True, "mode": "breathing", "rgb": [10, 20, 30], "speed": 1}
    assert read("sys/class/leds/asus::kbd_backlight/kbd_rgb_mode") == "1 1 10 20 30 1"
    assert client.get("/api/keyboard").get_json() == body

    from coolpilot.hw import keyboard_rgb
    assert keyboard_rgb.enforce() == {"keyboard_rgb": "ok"}


def test_keyboard_rgb_validation(client):
    assert client.post("/api/keyboard", json={"mode": "nope", "rgb": [0, 0, 0], "speed": 0}).status_code == 400
    assert client.post("/api/keyboard", json={"mode": "static", "rgb": [999, 0, 0], "speed": 0}).status_code == 400
    assert client.post("/api/keyboard", json={"mode": "static", "rgb": [0, 0, 0], "speed": 9}).status_code == 400


def test_kbd_backlight_works_on_non_asus_led_name(client):
    """Keyboard backlight brightness (and RGB, if the vendor exposes it) must work
    off the kernel's own `<driver>::kbd_backlight` LED-class convention, not just
    ASUS's literal name - so it isn't ASUS-exclusive on hardware that also has one."""
    import os
    import shutil

    from coolpilot.hw import sysfs
    asus_dir = os.path.join(sysfs.ROOT, "sys/class/leds/asus::kbd_backlight")
    other_dir = os.path.join(sysfs.ROOT, "sys/class/leds/dell::kbd_backlight")
    shutil.move(asus_dir, other_dir)
    try:
        s = client.get("/api/settings").get_json()
        kbd = next(x for x in s if x["key"] == "kbd_backlight")
        assert kbd["available"] is True and kbd["max"] == 3
        assert client.post("/api/settings/kbd_backlight", json={"value": 2}).status_code == 200
        assert read("sys/class/leds/dell::kbd_backlight/brightness") == "2"
    finally:
        shutil.move(other_dir, asus_dir)


def test_keyboard_rgb_not_available(client, monkeypatch):
    from coolpilot.hw import keyboard_rgb
    monkeypatch.setattr(keyboard_rgb, "available", lambda: False)
    assert client.get("/api/keyboard").get_json()["available"] is False
    assert client.post("/api/keyboard", json={"mode": "static", "rgb": [0, 0, 0], "speed": 0}).status_code == 400
    assert keyboard_rgb.enforce() == {}


# ----------------------------------------------------------------- pointer (touchpad/mouse) speed
def test_pointer_not_available_with_no_session(client, monkeypatch):
    from coolpilot.desktop import session
    monkeypatch.setattr(session, "sessions", lambda: [])
    assert client.get("/api/pointer").get_json() == {
        "desktop": None,
        "touchpad": {"available": False, "value": None, "min": -1.0, "max": 1.0},
        "mouse": {"available": False, "value": None, "min": -1.0, "max": 1.0},
    }
    assert client.post("/api/pointer/mouse", json={"value": 0.2}).status_code == 400


def test_pointer_hyprland_roundtrip(client, monkeypatch, tmp_path):
    import json as _json
    from coolpilot.desktop import pointer, session

    rundir = tmp_path / "run"
    (rundir / "hypr" / "sig1").mkdir(parents=True)
    home = tmp_path / "home"
    home.mkdir()
    monkeypatch.setattr(session, "sessions", lambda: [(1000, str(rundir))])
    monkeypatch.setattr(pointer.pwd, "getpwuid", lambda uid: type("P", (), {"pw_dir": str(home)})())

    devices = {"mice": [{"name": "abcd-mouse"}, {"name": "abcd-touchpad"}]}

    class R:
        def __init__(self, returncode=0, stdout=""):
            self.returncode, self.stdout = returncode, stdout

    def fake_run(uid, rd, cmd, **kw):
        if cmd[:3] == ["hyprctl", "-j", "devices"]:
            return R(stdout=_json.dumps(devices))
        if cmd[:3] == ["hyprctl", "-j", "getoption"]:
            return R(stdout='{"option": "input:sensitivity", "float": 0.1}')
        if cmd == ["hyprctl", "reload"]:
            return R()
        return R(returncode=1)

    monkeypatch.setattr(session, "run_as_user", fake_run)

    body = client.get("/api/pointer").get_json()
    assert body["desktop"] == "hyprland"
    assert body["mouse"]["value"] == 0.1 and body["touchpad"]["value"] == 0.1

    r = client.post("/api/pointer/touchpad", json={"value": -0.4})
    assert r.status_code == 200
    assert r.get_json()["touchpad"]["value"] == -0.4

    text = (home / ".config" / "hypr" / "input.lua").read_text()
    assert pointer.HYPR_BEGIN in text and pointer.HYPR_END in text
    assert 'name = "abcd-touchpad", sensitivity = -0.4' in text


def test_pointer_value_and_kind_validated(client, monkeypatch):
    from coolpilot.desktop import session
    monkeypatch.setattr(session, "sessions", lambda: [(1000, "/nonexistent")])
    assert client.post("/api/pointer/mouse", json={"value": 2}).status_code == 400
    assert client.post("/api/pointer/nonsense", json={"value": 0.1}).status_code == 400


def test_pointer_input_lua_export(client, monkeypatch, tmp_path):
    from coolpilot.desktop import pointer, session
    rundir = tmp_path / "run"
    (rundir / "hypr" / "sig1").mkdir(parents=True)
    home = tmp_path / "home"
    (home / ".config" / "hypr").mkdir(parents=True)
    (home / ".config" / "hypr" / "input.lua").write_text("-- my config\n")
    monkeypatch.setattr(session, "sessions", lambda: [(1000, str(rundir))])
    monkeypatch.setattr(pointer.pwd, "getpwuid", lambda uid: type("P", (), {"pw_dir": str(home)})())

    body = client.get("/api/pointer/input-lua").get_json()
    assert body == {"available": True, "content": "-- my config\n", "path": str(home / ".config" / "hypr" / "input.lua")}


def test_pointer_input_lua_not_available_without_session(client, monkeypatch):
    from coolpilot.desktop import session
    monkeypatch.setattr(session, "sessions", lambda: [])
    assert client.get("/api/pointer/input-lua").get_json() == {"available": False, "content": None, "path": None}


class _R:
    def __init__(self, returncode=0, stdout=""):
        self.returncode, self.stdout = returncode, stdout


def test_pointer_input_lua_apply_roundtrip(client, monkeypatch, tmp_path):
    import os
    from coolpilot.desktop import pointer, session
    rundir = tmp_path / "run"
    (rundir / "hypr" / "sig1").mkdir(parents=True)
    home = tmp_path / "home"
    (home / ".config" / "hypr").mkdir(parents=True)
    original = "-- old config\n"
    path = home / ".config" / "hypr" / "input.lua"
    path.write_text(original)
    monkeypatch.setattr(session, "sessions", lambda: [(1000, str(rundir))])
    monkeypatch.setattr(pointer.pwd, "getpwuid", lambda uid: type("P", (), {"pw_dir": str(home)})())

    def fake_run(uid, rd, cmd, **kw):
        if cmd == ["hyprctl", "configerrors"]:
            return _R(stdout="")
        if cmd == ["hyprctl", "reload"]:
            return _R()
        return _R(returncode=1)
    monkeypatch.setattr(session, "run_as_user", fake_run)

    new_content = '-- new config\nhl.device({ name = "x", sensitivity = 0.1 })\n'
    body = client.post("/api/pointer/input-lua", json={"content": new_content}).get_json()
    assert body["available"] is True
    assert body["content"] == new_content
    assert body["backup"] and os.path.exists(body["backup"])
    assert open(body["backup"]).read() == original
    assert path.read_text() == new_content


def test_pointer_input_lua_apply_rolls_back_on_new_error(client, monkeypatch, tmp_path):
    from coolpilot.desktop import pointer, session
    rundir = tmp_path / "run"
    (rundir / "hypr" / "sig1").mkdir(parents=True)
    home = tmp_path / "home"
    (home / ".config" / "hypr").mkdir(parents=True)
    original = "-- old config\n"
    path = home / ".config" / "hypr" / "input.lua"
    path.write_text(original)
    monkeypatch.setattr(session, "sessions", lambda: [(1000, str(rundir))])
    monkeypatch.setattr(pointer.pwd, "getpwuid", lambda uid: type("P", (), {"pw_dir": str(home)})())

    calls = {"n": 0}

    def fake_run(uid, rd, cmd, **kw):
        if cmd == ["hyprctl", "configerrors"]:
            calls["n"] += 1
            return _R(stdout="" if calls["n"] == 1 else "Config error: bad syntax")
        if cmd == ["hyprctl", "reload"]:
            return _R()
        return _R(returncode=1)
    monkeypatch.setattr(session, "run_as_user", fake_run)

    r = client.post("/api/pointer/input-lua", json={"content": "broken(("})
    assert r.status_code == 400
    assert "restored" in r.get_json()["error"]
    assert path.read_text() == original


def test_pointer_input_lua_apply_rejects_empty(client, monkeypatch, tmp_path):
    from coolpilot.desktop import session
    rundir = tmp_path / "run"
    (rundir / "hypr" / "sig1").mkdir(parents=True)
    monkeypatch.setattr(session, "sessions", lambda: [(1000, str(rundir))])
    assert client.post("/api/pointer/input-lua", json={"content": "   "}).status_code == 400


def test_pointer_input_lua_apply_without_session(client, monkeypatch):
    from coolpilot.desktop import session
    monkeypatch.setattr(session, "sessions", lambda: [])
    assert client.post("/api/pointer/input-lua", json={"content": "x = 1"}).status_code == 400


# ----------------------------------------------------------------- monitors (Hyprland only)
class _MR:
    def __init__(self, returncode=0, stdout=""):
        self.returncode, self.stdout = returncode, stdout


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


def _json_dumps(obj):
    import json
    return json.dumps(obj)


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
            return _MR(stdout=_json_dumps(LIVE_MONITORS))
        return _MR(returncode=1)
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
            return _MR(stdout=_json_dumps(LIVE_MONITORS))
        if cmd == ["hyprctl", "configerrors"]:
            return _MR(stdout="")
        if cmd == ["hyprctl", "reload"]:
            return _MR()
        return _MR(returncode=1)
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
        _MR(stdout=_json_dumps(LIVE_MONITORS)) if cmd[:3] == ["hyprctl", "-j", "monitors"] else _MR(returncode=1)))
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
            return _MR(stdout=_json_dumps(LIVE_MONITORS))
        if cmd == ["hyprctl", "configerrors"]:
            calls["n"] += 1
            return _MR(stdout="" if calls["n"] == 1 else "Config error: bad syntax")
        if cmd == ["hyprctl", "reload"]:
            return _MR()
        return _MR(returncode=1)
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
            return _MR(stdout=_json_dumps(LIVE_MONITORS))
        if cmd == ["hyprctl", "configerrors"]:
            return _MR(stdout="")
        if cmd == ["hyprctl", "reload"]:
            return _MR()
        return _MR(returncode=1)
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
            return _MR(stdout=_json_dumps(LIVE_MONITORS))
        if cmd == ["hyprctl", "configerrors"]:
            return _MR(stdout="")
        if cmd == ["hyprctl", "reload"]:
            return _MR()
        return _MR(returncode=1)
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


# ----------------------------------------------------------------- night light (Hyprland only)
class _NR:
    def __init__(self, returncode=0, stdout=""):
        self.returncode, self.stdout = returncode, stdout


def _nightlight_session(monkeypatch, tmp_path):
    from coolpilot.desktop import night_light, session
    rundir = tmp_path / "run"
    (rundir / "hypr" / "sig1").mkdir(parents=True, exist_ok=True)
    (rundir / "wayland-1").touch(exist_ok=True)
    home = tmp_path / "home"
    home.mkdir(exist_ok=True)
    monkeypatch.setattr(session, "sessions", lambda: [(1000, str(rundir))])
    monkeypatch.setattr(night_light.pwd, "getpwuid", lambda uid: type("P", (), {"pw_dir": str(home)})())
    return rundir, home


def _fake_hyprsunset(monkeypatch, running=False, temp=6500, stuck=0):
    """A minimal stateful fake of the hyprsunset daemon + its hyprctl IPC.
    `stuck` silently ignores that many `temperature <N>` sets first, simulating
    a freshly-started daemon re-applying its own default over us."""
    from coolpilot.desktop import night_light, session
    state = {"running": running, "temp": temp, "set_calls": 0, "kill_calls": 0, "launch_calls": 0}

    def fake_run_as_user(uid, rd, cmd, **kw):
        if cmd[:2] == ["setsid", "uwsm-app"]:
            state["launch_calls"] += 1
            state["running"] = True
            return None
        if cmd[0] == "hyprctl":
            if not state["running"]:
                return _NR(returncode=3, stdout="")
            args = cmd[1:]
            if args[:2] == ["hyprsunset", "temperature"] and len(args) == 2:
                return _NR(stdout=str(state["temp"]) if state["temp"] is not None else "")
            if args[:2] == ["hyprsunset", "temperature"] and len(args) == 3:
                state["set_calls"] += 1
                if state["set_calls"] > stuck:
                    state["temp"] = int(args[2])
                return _NR()
            if args[:2] == ["hyprsunset", "identity"]:
                state["temp"] = None
                return _NR()
        return _NR(returncode=1)

    def fake_kill(uid):
        state["kill_calls"] += 1
        state["running"] = False

    monkeypatch.setattr(session, "run_as_user", fake_run_as_user)
    monkeypatch.setattr(night_light, "_daemon_running", lambda uid: state["running"])
    monkeypatch.setattr(night_light, "_kill_daemon", fake_kill)
    monkeypatch.setattr(night_light.time, "sleep", lambda s: None)
    return state


def test_nightlight_not_available_without_session(client, monkeypatch):
    from coolpilot.desktop import session
    monkeypatch.setattr(session, "sessions", lambda: [])
    d = client.get("/api/nightlight").get_json()
    assert d["available"] is False and d["daemon_running"] is False and d["live_temp"] is None
    assert d["mode"] == "off"
    assert client.post("/api/nightlight", json={"mode": "permanent", "permanent_temp": 4000}).status_code == 400


def test_nightlight_session_but_daemon_not_reachable(client, monkeypatch, tmp_path):
    from coolpilot.desktop import night_light
    _nightlight_session(monkeypatch, tmp_path)
    monkeypatch.setattr(night_light, "_daemon_running", lambda uid: False)
    d = client.get("/api/nightlight").get_json()
    assert d["available"] is True and d["daemon_running"] is False and d["live_temp"] is None


def test_nightlight_set_off_writes_single_identity_profile(client, monkeypatch, tmp_path):
    from coolpilot.desktop import night_light
    rundir, home = _nightlight_session(monkeypatch, tmp_path)
    state = _fake_hyprsunset(monkeypatch, running=False)

    r = client.post("/api/nightlight", json={"mode": "off"})
    assert r.status_code == 200
    text = (home / ".config" / "hypr" / "hyprsunset.conf").read_text()
    assert night_light.CONF_BEGIN in text and night_light.CONF_END in text
    assert "identity = true" in text
    assert state["launch_calls"] == 0  # off with nothing running shouldn't start the daemon
    from coolpilot.tuning import config_store
    assert config_store.config()["nightlight"]["mode"] == "off"


def test_nightlight_permanent_neutralizes_foreign_profile_and_leaves_rest_alone(client, monkeypatch, tmp_path):
    rundir, home = _nightlight_session(monkeypatch, tmp_path)
    _fake_hyprsunset(monkeypatch, running=False)
    conf = home / ".config" / "hypr" / "hyprsunset.conf"
    conf.parent.mkdir(parents=True, exist_ok=True)
    conf.write_text(
        "# a comment the user wrote\n"
        "profile {\n    time = 07:00\n    identity = true\n}\n"
    )

    r = client.post("/api/nightlight", json={"mode": "permanent", "permanent_temp": 4500})
    assert r.status_code == 200
    text = conf.read_text()
    assert "# a comment the user wrote" in text  # non-profile content untouched
    assert "# profile {" in text and "#     identity = true" in text  # foreign profile commented out
    assert "profile {\n    time = 00:00\n    temperature = 4500\n}" in text  # CoolPilot's own block, live
    assert any(p.name.startswith("hyprsunset.conf.bak.") for p in conf.parent.iterdir())


def test_nightlight_off_does_not_neutralize_foreign_profiles(client, monkeypatch, tmp_path):
    _nightlight_session(monkeypatch, tmp_path)
    _fake_hyprsunset(monkeypatch, running=False)
    from coolpilot.desktop import night_light
    conf_path = night_light._conf_path(1000)
    import os
    os.makedirs(os.path.dirname(conf_path), exist_ok=True)
    with open(conf_path, "w") as f:
        f.write("profile {\n    time = 07:00\n    identity = true\n}\n")

    client.post("/api/nightlight", json={"mode": "off"})
    with open(conf_path) as f:
        text = f.read()
    assert "profile {\n    time = 07:00\n    identity = true\n}" in text  # left exactly as-is


def test_nightlight_writes_and_removes_autostart(client, monkeypatch, tmp_path):
    from coolpilot.desktop import night_light
    rundir, home = _nightlight_session(monkeypatch, tmp_path)
    _fake_hyprsunset(monkeypatch, running=False)
    autostart = home / ".config" / "hypr" / "autostart.lua"

    client.post("/api/nightlight", json={"mode": "permanent", "permanent_temp": 4000})
    text = autostart.read_text()
    assert 'o.launch_on_start("hyprsunset")' in text
    assert night_light.AUTOSTART_BEGIN in text and night_light.AUTOSTART_END in text

    client.post("/api/nightlight", json={"mode": "off"})
    text = autostart.read_text()
    assert 'launch_on_start' not in text


def test_nightlight_set_permanent_starts_daemon_and_retries_until_it_sticks(client, monkeypatch, tmp_path):
    _nightlight_session(monkeypatch, tmp_path)
    state = _fake_hyprsunset(monkeypatch, running=False, stuck=3)

    r = client.post("/api/nightlight", json={"mode": "permanent", "permanent_temp": 3500})
    assert r.status_code == 200
    d = r.get_json()
    assert d["live_temp"] == 3500 and d["daemon_running"] is True
    assert state["launch_calls"] == 1
    assert state["set_calls"] > 3  # really retried past the stuck attempts


def test_nightlight_set_schedule_writes_two_profiles_and_restarts_on_change(client, monkeypatch, tmp_path):
    rundir, home = _nightlight_session(monkeypatch, tmp_path)
    state = _fake_hyprsunset(monkeypatch, running=True, temp=6500)

    body = {"mode": "schedule", "day_temp": 6000, "day_time": "08:00", "night_temp": 3000, "night_time": "21:00"}
    r = client.post("/api/nightlight", json=body)
    assert r.status_code == 200
    d = r.get_json()
    assert d["restarted"] is True
    assert state["kill_calls"] == 1 and state["launch_calls"] == 1
    text = (home / ".config" / "hypr" / "hyprsunset.conf").read_text()
    assert text.count("profile {") == 2
    assert "time = 08:00" in text and "temperature = 6000" in text
    assert "time = 21:00" in text and "temperature = 3000" in text
    assert text.index("08:00") < text.index("21:00")  # chronological order


def test_nightlight_set_schedule_no_restart_when_unchanged(client, monkeypatch, tmp_path):
    _nightlight_session(monkeypatch, tmp_path)
    state = _fake_hyprsunset(monkeypatch, running=True)
    body = {"mode": "schedule", "day_temp": 6000, "day_time": "08:00", "night_temp": 3000, "night_time": "21:00"}
    client.post("/api/nightlight", json=body)
    state["kill_calls"] = state["launch_calls"] = 0
    r = client.post("/api/nightlight", json=body)
    assert r.get_json()["restarted"] is False
    assert state["kill_calls"] == 0 and state["launch_calls"] == 0


def test_nightlight_permanent_temp_change_restarts_if_daemon_already_running(client, monkeypatch, tmp_path):
    """A running daemon only re-reads hyprsunset.conf at its own startup, so an
    unrestarted permanent-mode change would leave a stale "00:00" profile that
    re-fires at the next midnight, silently undoing the new temperature."""
    _nightlight_session(monkeypatch, tmp_path)
    state = _fake_hyprsunset(monkeypatch, running=True, temp=4200)
    client.post("/api/nightlight", json={"mode": "permanent", "permanent_temp": 4200})
    state["kill_calls"] = state["launch_calls"] = 0

    r = client.post("/api/nightlight", json={"mode": "permanent", "permanent_temp": 5000})
    d = r.get_json()
    assert d["restarted"] is True
    assert state["kill_calls"] == 1 and state["launch_calls"] == 1
    assert d["live_temp"] == 5000


def test_nightlight_schedule_to_off_kills_the_daemon(client, monkeypatch, tmp_path):
    """Off must actually stop the daemon, not just push identity - otherwise the
    stale schedule it already loaded keeps auto-firing at its own times later."""
    _nightlight_session(monkeypatch, tmp_path)
    state = _fake_hyprsunset(monkeypatch, running=True)
    client.post("/api/nightlight", json={
        "mode": "schedule", "day_temp": 6000, "day_time": "08:00", "night_temp": 3000, "night_time": "21:00"})
    assert state["running"] is True
    state["kill_calls"] = 0

    r = client.post("/api/nightlight", json={"mode": "off"})
    assert r.get_json()["restarted"] is False
    assert state["kill_calls"] == 1
    assert state["running"] is False


def test_nightlight_validation_rejects_bad_input(client, monkeypatch, tmp_path):
    _nightlight_session(monkeypatch, tmp_path)
    _fake_hyprsunset(monkeypatch, running=True)
    assert client.post("/api/nightlight", json={"mode": "permanent", "permanent_temp": 500}).status_code == 400
    assert client.post("/api/nightlight", json={"mode": "permanent", "permanent_temp": 9000}).status_code == 400
    assert client.post("/api/nightlight", json={
        "mode": "schedule", "day_time": "25:99", "night_time": "20:00"}).status_code == 400
    assert client.post("/api/nightlight", json={
        "mode": "schedule", "day_time": "08:00", "night_time": "08:00"}).status_code == 400
    assert client.post("/api/nightlight", json={"mode": "nonsense"}).status_code == 400


def test_nightlight_enforce_at_boot_replays_saved_schedule(monkeypatch, tmp_path):
    from coolpilot.desktop import night_light, session
    from coolpilot.tuning import config_store
    _nightlight_session(monkeypatch, tmp_path)
    assert night_light.enforce() == {}  # nothing saved yet

    config_store.update_config(nightlight={
        "mode": "schedule", "permanent_temp": 4000,
        "day_temp": 6500, "day_time": "07:00", "night_temp": 4000, "night_time": "20:00"})
    monkeypatch.setattr(session, "sessions", lambda: [])
    assert night_light.enforce() == {"nightlight": "skipped: no Hyprland session"}

    rundir, home = _nightlight_session(monkeypatch, tmp_path)
    state = _fake_hyprsunset(monkeypatch, running=False)
    assert night_light.enforce() == {"nightlight": "ok"}
    assert state["launch_calls"] == 1
    assert state["kill_calls"] == 0  # a boot replay of unchanged config must never force a restart


def test_nightlight_no_session_rejects_post(client, monkeypatch):
    from coolpilot.desktop import session
    monkeypatch.setattr(session, "sessions", lambda: [])
    assert client.post("/api/nightlight", json={"mode": "permanent", "permanent_temp": 4000}).status_code == 400


# ----------------------------------------------------------------- workspaces (Hyprland only)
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
    import json
    if cmd[:3] == ["hyprctl", "-j", "workspaces"]:
        return _MR(stdout=json.dumps(LIVE_WORKSPACES))
    if cmd[:3] == ["hyprctl", "-j", "clients"]:
        return _MR(stdout=json.dumps(LIVE_CLIENTS))
    if cmd[:3] == ["hyprctl", "-j", "monitors"]:
        return _MR(stdout=json.dumps(LIVE_MONITORS_WS))
    return _MR(returncode=1)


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
            return _MR()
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
            return _MR()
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


# ----------------------------------------------------------------- profiles
def test_stability_on_and_off(client):
    r = client.post("/api/stability", json={"enabled": True})
    assert r.status_code == 200
    res = r.get_json()["results"]
    assert res["cpu_boost"] == "ok" and res["ppt_pl1"] == "ok"
    assert read("sys/firmware/acpi/platform_profile") == "quiet"
    assert read("sys/devices/system/cpu/cpu0/cpufreq/scaling_max_freq") == "3000000"
    assert read(f"{ARM}/ppt_pl1_spl/current_value") == "35"
    assert read("sys/class/power_supply/BAT1/charge_control_end_threshold") == "80"

    client.post("/api/stability", json={"enabled": False})
    assert read("sys/firmware/acpi/platform_profile") == "balanced"
    assert read(f"{ARM}/ppt_pl1_spl/current_value") == "80"
    assert read("sys/devices/system/cpu/cpu0/cpufreq/boost") == "1"


def test_save_apply_delete_user_profile(client):
    client.post("/api/settings/charge_limit", json={"value": 60})
    assert client.post("/api/profiles", json={"name": "Mine"}).status_code == 200
    client.post("/api/settings/charge_limit", json={"value": 100})
    assert client.post("/api/profiles/Mine/apply").status_code == 200
    assert read("sys/class/power_supply/BAT1/charge_control_end_threshold") == "60"
    assert client.delete("/api/profiles/Mine").status_code == 200
    assert client.post("/api/profiles/Mine/apply").status_code == 404


def test_builtin_protected(client):
    assert client.delete("/api/profiles/Stability").status_code == 400
    assert client.post("/api/profiles", json={"name": "Stability"}).status_code == 400


def test_boot_profile(client):
    from coolpilot.tuning import config_store, profiles
    client.post("/api/profiles/Quiet/boot", json={"enabled": True})
    assert config_store.config()["boot_profile"] == "Quiet"
    results = profiles.apply_boot()
    assert results["platform_profile"] == "ok"
    assert read("sys/firmware/acpi/platform_profile") == "quiet"


def test_factory_defaults(client):
    client.post("/api/profiles/Stability/apply")
    client.post("/api/fans/1", json={"custom": True})
    client.post("/api/profiles/Factory defaults/apply")
    assert read(f"{ARM}/ppt_pl1_spl/current_value") == "80"
    assert read("sys/devices/system/cpu/cpu0/cpufreq/scaling_max_freq") == "4553000"
    assert read("sys/class/hwmon/hwmon9/pwm1_enable") == "2"


# ----------------------------------------------------------------- sensors
def test_sensors(client):
    s = client.get("/api/sensors").get_json()
    assert s["cpu"]["temp"] == 55.0
    assert s["battery"]["watts"] == 20.0 and s["battery"]["ac"] is False
    assert s["ram"]["total_gb"] == 15.3
    assert s["profile"] == "balanced"


# ----------------------------------------------------------------- battery limits (firmware swaps ranges)
def _on_battery_limits():
    from conftest import w
    w("sys/class/power_supply/ACAD/online", 0)
    for attr, cur, lo, hi in [("nv_dynamic_boost", 0, 0, 0), ("ppt_pl1_spl", 45, 15, 65),
                              ("ppt_pl2_sppt", 54, 35, 65), ("ppt_pl3_fppt", 65, 35, 65)]:
        w(f"{ARM}/{attr}/current_value", cur)
        w(f"{ARM}/{attr}/min_value", lo)
        w(f"{ARM}/{attr}/max_value", hi)
        w(f"{ARM}/{attr}/default_value", cur)


def test_stability_on_battery_has_no_failures(client):
    from coolpilot.tuning import profiles
    _on_battery_limits()
    res = client.post("/api/stability", json={"enabled": True}).get_json()["results"]
    assert all(profiles.is_ok(v) for v in res.values()), res
    assert res["gpu_dynamic_boost"].startswith("skipped: fixed at 0W")
    assert read(f"{ARM}/nv_dynamic_boost/current_value") == "0"      # untouched
    assert read(f"{ARM}/nv_temp_target/current_value") == "75"       # MIN on this range
    assert read(f"{ARM}/ppt_pl1_spl/current_value") == "35"


def test_stability_on_charger_uses_minimum_gpu_boost(client):
    client.post("/api/stability", json={"enabled": True})
    assert read(f"{ARM}/nv_dynamic_boost/current_value") == "5"


def test_profile_values_clamped_to_battery_range(client):
    from coolpilot.tuning import profiles
    res = profiles.apply_settings({"ppt_pl1": 80, "ppt_pl3": 80})
    assert res["ppt_pl1"] == "ok"
    _on_battery_limits()
    res = profiles.apply_settings({"ppt_pl1": 80, "ppt_pl3": 80, "gpu_dynamic_boost": 25})
    assert res["ppt_pl1"] == "ok: limited to 65W on battery"
    assert read(f"{ARM}/ppt_pl1_spl/current_value") == "65"
    assert res["gpu_dynamic_boost"].startswith("skipped")


def test_locked_setting_direct_change_explains(client):
    _on_battery_limits()
    r = client.post("/api/settings/gpu_dynamic_boost", json={"value": 0})
    assert r.status_code == 400 and "plug in the charger" in r.get_json()["error"]
    s = {x["key"]: x for x in client.get("/api/settings").get_json()}
    assert s["gpu_dynamic_boost"]["locked"] is True and s["ppt_pl1"]["locked"] is False


def test_reapply_uses_last_applied_profile(client):
    from coolpilot.tuning import profiles
    client.post("/api/profiles/Quiet/boot", json={"enabled": True})
    client.post("/api/profiles/Performance/apply")
    client.post("/api/settings/platform_profile", json={"value": "balanced"})  # manual change clears active
    assert profiles.apply_boot(reapply=True)["platform_profile"] == "ok"
    assert read("sys/firmware/acpi/platform_profile") == "quiet"            # fell back to boot profile
    client.post("/api/profiles/Performance/apply")
    profiles.apply_boot(reapply=True)
    assert read("sys/firmware/acpi/platform_profile") == "performance"      # last applied wins


# ----------------------------------------------------------------- configurable Stability page
def _state(client):
    return client.get("/api/stability").get_json()


def _item(state, key):
    return next(i for i in state["items"] if i["key"] == key)


def test_stability_excluded_item_not_applied(client):
    r = client.post("/api/stability/config", json={"items": {"charge_limit": {"enabled": False}}})
    assert r.status_code == 200
    client.post("/api/stability", json={"enabled": True})
    assert read("sys/class/power_supply/BAT1/charge_control_end_threshold") == "100"
    assert read("sys/firmware/acpi/platform_profile") == "quiet"
    st = _state(client)
    assert st["on"] and _item(st, "charge_limit")["status"] == "off"
    assert _item(st, "platform_profile")["status"] == "applied"


def test_stability_changes_apply_live_and_disabling_restores(client):
    client.post("/api/stability", json={"enabled": True})
    assert read(f"{ARM}/ppt_pl1_spl/current_value") == "35"
    client.post("/api/stability/config", json={"items": {"cpu_max_mhz": {"value": 2500}}})
    assert read("sys/devices/system/cpu/cpu0/cpufreq/scaling_max_freq") == "2500000"
    client.post("/api/stability/config", json={"items": {"ppt_pl1": {"enabled": False}}})
    assert read(f"{ARM}/ppt_pl1_spl/current_value") == "80"   # back to before-Stability value
    assert read(f"{ARM}/ppt_pl2_sppt/current_value") == "45"  # others untouched


def test_stability_reset_item_and_all(client):
    client.post("/api/stability/config", json={"items": {"cpu_max_mhz": {"value": 2000}, "epp": {"enabled": False}}})
    st = _state(client)
    assert _item(st, "cpu_max_mhz")["customized"] and _item(st, "epp")["customized"]
    st = client.post("/api/stability/reset", json={"key": "cpu_max_mhz"}).get_json()["state"]
    assert _item(st, "cpu_max_mhz")["value"] == 3000 and _item(st, "epp")["customized"]
    st = client.post("/api/stability/reset", json={}).get_json()["state"]
    assert not any(i["customized"] for i in st["items"])


def test_stability_survives_manual_change_and_off_restores_only_managed(client):
    client.post("/api/stability/config", json={"items": {"charge_limit": {"enabled": False}}})
    client.post("/api/stability", json={"enabled": True})
    client.post("/api/settings/cpu_max_mhz", json={"value": 3500})   # manual tweak
    client.post("/api/settings/charge_limit", json={"value": 60})    # not managed by Stability
    st = _state(client)
    assert st["on"] is True and _item(st, "cpu_max_mhz")["status"] == "different"
    client.post("/api/stability", json={"enabled": False})
    assert read("sys/devices/system/cpu/cpu0/cpufreq/scaling_max_freq") == "3100000"  # restored
    assert read("sys/class/power_supply/BAT1/charge_control_end_threshold") == "60"   # left alone
    assert _state(client)["on"] is False


def test_stability_switches_fans_by_default(client):
    from coolpilot.hw import fans
    client.post("/api/stability", json={"enabled": True})
    assert read("sys/class/hwmon/hwmon9/pwm1_enable") == "1"
    assert read("sys/class/hwmon/hwmon9/pwm1_auto_point1_pwm") == str(fans.PRESETS["stability"][0][1])
    assert _state(client)["fans"]["status"] == "applied"
    client.post("/api/stability", json={"enabled": False})
    assert read("sys/class/hwmon/hwmon9/pwm1_enable") == "2"  # back to the Fans page mode (Default)


def test_stability_fan_option(client):
    from coolpilot.hw import fans
    client.post("/api/stability/config", json={"fans": {"enabled": True, "preset": "cool"}})
    client.post("/api/stability", json={"enabled": True})
    assert read("sys/class/hwmon/hwmon9/pwm1_enable") == "1"
    assert read("sys/class/hwmon/hwmon9/pwm2_auto_point1_pwm") == str(fans.PRESETS["cool"][0][1])
    assert _state(client)["fans"]["status"] == "applied"
    client.post("/api/stability/config", json={"fans": {"enabled": False}})
    assert read("sys/class/hwmon/hwmon9/pwm1_enable") == "2"  # back to firmware auto


def test_stability_config_validation(client):
    bad = [{"items": {"nope": {"enabled": True}}},
           {"items": {"cpu_max_mhz": {"value": 99999}}},
           {"items": {"platform_profile": {"value": "turbo"}}},
           {"items": {"cpu_boost": {"enabled": "yes"}}},
           {"items": {"ppt_pl1": {"value": 999}}},
           {"fans": {"preset": "hurricane"}}]
    for body in bad:
        assert client.post("/api/stability/config", json=body).status_code == 400, body
    ok = client.post("/api/stability/config", json={"items": {"ppt_pl1": {"value": "__min__"}}})
    assert ok.status_code == 200


def test_stability_boot_toggle_and_counts(client):
    st = client.post("/api/stability/boot", json={"enabled": True}).get_json()
    assert st["boot"] is True
    assert st["enabled_count"] == st["total_count"]  # everything on by default, fans included
    assert client.post("/api/stability/boot", json={"enabled": False}).get_json()["boot"] is False


def test_stability_status_firmware_on_battery(client):
    _on_battery_limits()
    client.post("/api/stability", json={"enabled": True})
    st = _state(client)
    assert _item(st, "gpu_dynamic_boost")["status"] == "firmware"
    assert st["power_source"] == "on battery"


def test_stability_on_from_older_install_is_recognised(client):
    from coolpilot.tuning import config_store
    config_store.update_config(active_profile="Stability")  # what the previous version stored
    assert client.get("/api/stability").get_json()["on"] is True


# ----------------------------------------------------------------- fan mode buttons + factory reset
HW = "sys/class/hwmon/hwmon9"


def _firmware_reloads_curves():
    """What the firmware does after a reboot / sleep / Silent-Balanced-Turbo change."""
    from conftest import w
    for fan in (1, 2):
        w(f"{HW}/pwm{fan}_enable", 2)


def test_fan_mode_stability_and_default(client):
    from coolpilot.hw import fans
    d = client.post("/api/fans/mode", json={"mode": "stability"}).get_json()
    assert d["mode"] == "stability" and d["controlled_by"] == "stability"
    assert read(f"{HW}/pwm1_enable") == "1" and read(f"{HW}/pwm2_enable") == "1"
    assert read(f"{HW}/pwm1_auto_point1_pwm") == str(fans.PRESETS["stability"][0][1])
    d = client.post("/api/fans/mode", json={"mode": "default"}).get_json()
    assert d["mode"] == "default" and read(f"{HW}/pwm1_enable") == "2"
    assert client.post("/api/fans/mode", json={"mode": "jet"}).status_code == 400


def test_fan_mode_survives_performance_mode_change(client):
    client.post("/api/fans/mode", json={"mode": "stability"})
    _firmware_reloads_curves()
    client.post("/api/settings/platform_profile", json={"value": "performance"})
    assert read(f"{HW}/pwm1_enable") == "1"


def test_fan_mode_reapplied_at_boot_without_boot_profile(client):
    from coolpilot.tuning import profiles
    client.post("/api/fans/mode", json={"mode": "stability"})
    _firmware_reloads_curves()
    profiles.apply_boot()
    assert read(f"{HW}/pwm1_enable") == "1"


def test_hand_edited_curve_becomes_custom_and_sticks(client):
    pts = [[40, 0], [50, 30], [60, 60], [65, 90], [70, 120], [80, 160], [85, 200], [90, 255]]
    d = client.post("/api/fans/1", json={"points": pts}).get_json()
    assert d["mode"] == "custom"
    _firmware_reloads_curves()
    client.post("/api/settings/platform_profile", json={"value": "quiet"})
    assert read(f"{HW}/pwm1_enable") == "1" and read(f"{HW}/pwm2_enable") == "2"
    assert read(f"{HW}/pwm1_auto_point2_pwm") == "30"


def test_stability_mode_fan_option_wins_then_hands_back(client):
    from coolpilot.hw import fans
    client.post("/api/fans/mode", json={"mode": "default"})
    client.post("/api/stability/config", json={"fans": {"enabled": True, "preset": "max"}})
    client.post("/api/stability", json={"enabled": True})
    assert client.get("/api/fans").get_json()["controlled_by"] == "stability_mode"
    assert read(f"{HW}/pwm1_auto_point1_pwm") == str(fans.PRESETS["max"][0][1])
    client.post("/api/stability", json={"enabled": False})
    assert read(f"{HW}/pwm1_enable") == "2"  # back to the Fans page choice (default)


def test_factory_defaults_match_the_os_boot_values(client, monkeypatch):
    """Factory defaults puts EPP and the minimum clock back where the OS leaves them at boot."""
    from conftest import w
    from coolpilot.hw import sysfs
    for c in sysfs.glob_rel("sys/devices/system/cpu/cpu*/cpufreq"):
        w(f"{c}/amd_pstate_lowest_nonlinear_freq", 1105800)
    assert sysfs.SETTINGS["cpu_min_mhz"].default() == 1105
    assert sysfs.SETTINGS["epp"].default() == "balance_performance"  # no power-profiles-daemon
    monkeypatch.setattr(sysfs.shutil, "which", lambda name: "/usr/bin/" + name)
    cases = [("balanced", 0, "balance_power"), ("balanced", 1, "balance_performance"),
             ("performance", 1, "performance"), ("quiet", 0, "power")]
    for prof, ac, epp in cases:
        w("sys/firmware/acpi/platform_profile", prof)
        w("sys/class/power_supply/ACAD/online", ac)
        assert sysfs.SETTINGS["epp"].default() == epp, (prof, ac)


def test_factory_reset_everything(client):
    from coolpilot.tuning import config_store, profiles, stability
    client.post("/api/settings/charge_limit", json={"value": 60})
    client.post("/api/profiles", json={"name": "Mine"})
    client.post("/api/stability/config", json={"items": {"cpu_max_mhz": {"value": 2000}}})
    client.post("/api/stability", json={"enabled": True})
    client.post("/api/stability/boot", json={"enabled": True})
    client.post("/api/fans/mode", json={"mode": "stability"})
    r = client.post("/api/reset", json={})
    assert r.status_code == 200
    assert all(profiles.is_ok(v) for v in r.get_json()["results"].values())
    assert read("sys/firmware/acpi/platform_profile") == "balanced"
    assert read(f"{ARM}/ppt_pl1_spl/current_value") == "80"
    assert read("sys/devices/system/cpu/cpu0/cpufreq/boost") == "1"
    assert read("sys/devices/system/cpu/cpu0/cpufreq/scaling_max_freq") == "4553000"
    assert read("sys/class/power_supply/BAT1/charge_control_end_threshold") == "100"
    assert read(f"{HW}/pwm1_enable") == "2"
    cfg = config_store.config()
    assert not stability.is_on() and cfg["boot_profile"] is None and cfg["fan_mode"] == "default"
    assert not any(i["customized"] for i in stability.state()["items"])
    names = [p["name"] for p in client.get("/api/profiles").get_json()["profiles"]]
    assert "Mine" in names                                   # kept by default
    client.post("/api/reset", json={"delete_profiles": True})
    names = [p["name"] for p in client.get("/api/profiles").get_json()["profiles"]]
    assert "Mine" not in names


def test_warranty_info_is_user_supplied(client):
    assert client.get("/api/system").get_json()["warranty"] is None   # nothing hard-coded
    assert client.post("/api/system/warranty", json={"end": "next year"}).status_code == 400
    assert client.post("/api/system/warranty", json={"territory": "x"}).status_code == 400
    d = client.post("/api/system/warranty", json={"start": "2025-01-01", "end": "2027-01-01",
                                                  "territory": "International"}).get_json()
    assert d["warranty"] == {"start": "2025-01-01", "end": "2027-01-01", "territory": "International", "note": None}
    assert client.post("/api/system/warranty", json={"clear": True}).get_json()["warranty"] is None


# ----------------------------------------------------------------- other laptops / distros
def test_intel_turbo_switch_is_inverted(client):
    import glob
    import os
    from conftest import ROOT, w
    for f in glob.glob(f"{ROOT}/sys/devices/system/cpu/cpu*/cpufreq/boost") + [f"{ROOT}/sys/devices/system/cpu/cpufreq/boost"]:
        os.remove(f)
    w("sys/devices/system/cpu/intel_pstate/no_turbo", 0)          # 0 = turbo allowed
    s = {x["key"]: x for x in client.get("/api/settings").get_json()}
    assert s["cpu_boost"]["available"] and s["cpu_boost"]["value"] is True
    client.post("/api/settings/cpu_boost", json={"value": False})
    assert read("sys/devices/system/cpu/intel_pstate/no_turbo") == "1"


def test_low_power_named_models(client):
    from conftest import w
    w("sys/firmware/acpi/platform_profile_choices", "low-power balanced performance")
    res = client.post("/api/stability", json={"enabled": True}).get_json()["results"]
    assert res["platform_profile"] == "ok"
    assert read("sys/firmware/acpi/platform_profile") == "low-power"


def test_battery_and_charger_found_by_type(client):
    import os
    import shutil
    from conftest import ROOT, w
    ps = f"{ROOT}/sys/class/power_supply"
    shutil.move(f"{ps}/BAT1", f"{ps}/BAT0")
    shutil.move(f"{ps}/ACAD", f"{ps}/AC0")
    w("sys/class/power_supply/AC0/online", 1)
    w("sys/class/power_supply/hidpp_battery_0/type", "Battery")       # a wireless mouse
    w("sys/class/power_supply/hidpp_battery_0/scope", "Device")
    s = client.get("/api/sensors").get_json()
    assert s["battery"]["ac"] is True and s["battery"]["percent"] == 77
    assert client.post("/api/settings/charge_limit", json={"value": 70}).status_code == 200
    assert read("sys/class/power_supply/BAT0/charge_control_end_threshold") == "70"
    shutil.rmtree(f"{ps}/BAT0"), shutil.rmtree(f"{ps}/AC0"), shutil.rmtree(f"{ps}/hidpp_battery_0")
    assert not os.path.exists(f"{ps}/BAT1")  # the autouse fixture rebuilds it for the next test


def test_intel_cpu_temperature(client):
    import shutil
    from conftest import ROOT, w
    shutil.rmtree(f"{ROOT}/sys/class/hwmon/hwmon5")
    w("sys/class/hwmon/hwmon3/name", "coretemp")
    w("sys/class/hwmon/hwmon3/temp1_input", 61000)
    assert client.get("/api/sensors").get_json()["cpu"]["temp"] == 61.0
    shutil.rmtree(f"{ROOT}/sys/class/hwmon/hwmon3")


# ----------------------------------------------------------------- Stability page sections: Default / Stability
def _section(state, sid):
    return next(x for x in state["sections"] if x["id"] == sid)


def test_section_default_puts_factory_values_back(client):
    client.post("/api/stability", json={"enabled": True})
    assert read(f"{ARM}/nv_temp_target/current_value") == "75"
    r = client.post("/api/stability/section", json={"section": "gpu", "mode": "default"}).get_json()
    assert read(f"{ARM}/nv_temp_target/current_value") == "87"       # factory
    assert read(f"{ARM}/nv_dynamic_boost/current_value") == "25"     # factory
    assert read(f"{ARM}/ppt_pl1_spl/current_value") == "35"          # other sections untouched
    st = r["state"]
    assert _section(st, "gpu")["mode"] == "default" and _section(st, "limits")["mode"] == "stability"
    assert st["on"] is True
    client.post("/api/stability", json={"enabled": False})
    assert read(f"{ARM}/nv_temp_target/current_value") == "87"       # stays factory after turning off


def test_section_stability_reincludes_and_applies(client):
    client.post("/api/stability", json={"enabled": True})
    client.post("/api/stability/section", json={"section": "cpu", "mode": "default"})
    assert read("sys/devices/system/cpu/cpu0/cpufreq/boost") == "1"
    assert read("sys/devices/system/cpu/cpu0/cpufreq/scaling_max_freq") == "4553000"
    client.post("/api/stability/section", json={"section": "cpu", "mode": "stability"})
    assert read("sys/devices/system/cpu/cpu0/cpufreq/boost") == "0"
    assert read("sys/devices/system/cpu/cpu0/cpufreq/scaling_max_freq") == "3000000"


def test_section_default_works_while_stability_is_off(client):
    client.post("/api/settings/charge_limit", json={"value": 60})
    client.post("/api/stability/section", json={"section": "battery", "mode": "default"})
    assert read("sys/class/power_supply/BAT1/charge_control_end_threshold") == "100"
    st = client.post("/api/stability/section", json={"section": "battery", "mode": "stability"}).get_json()["state"]
    assert read("sys/class/power_supply/BAT1/charge_control_end_threshold") == "100"  # applies only when on
    assert _section(st, "battery")["mode"] == "stability" and st["on"] is False


def test_section_mixed_and_heat_default_keeps_other_limits(client):
    client.post("/api/stability/config", json={"items": {"epp": {"enabled": False}}})
    assert _section(client.get("/api/stability").get_json(), "cpu")["mode"] == "mixed"
    client.post("/api/stability", json={"enabled": True})
    client.post("/api/stability/section", json={"section": "heat", "mode": "default"})
    assert read("sys/firmware/acpi/platform_profile") == "balanced"
    assert read(f"{ARM}/ppt_pl1_spl/current_value") == "35"         # re-applied after the mode change


def test_section_fans_default_and_stability(client):
    client.post("/api/fans/mode", json={"mode": "stability"})
    client.post("/api/stability/section", json={"section": "fans", "mode": "default"})
    assert read("sys/class/hwmon/hwmon9/pwm1_enable") == "2"
    assert client.get("/api/fans").get_json()["mode"] == "default"
    client.post("/api/stability", json={"enabled": True})
    client.post("/api/stability/section", json={"section": "fans", "mode": "stability"})
    assert read("sys/class/hwmon/hwmon9/pwm1_enable") == "1"


def test_section_validation(client):
    assert client.post("/api/stability/section", json={"section": "gpu", "mode": "turbo"}).status_code == 400
    assert client.post("/api/stability/section", json={"section": "wifi", "mode": "default"}).status_code == 400


# ----------------------------------------------------------------- device name in the nav
def test_device_name_from_dmi(client):
    from conftest import w
    from coolpilot.hw.device import device_name
    cases = [
        ("ASUSTeK COMPUTER INC.", "ASUS TUF Gaming A15 FA507NVR_FA507NVR", "", "ASUS TUF Gaming A15 FA507NVR"),
        ("ASUSTeK COMPUTER INC.", "ROG Zephyrus G14 GA402RJ_GA402RJ", "", "ASUS ROG Zephyrus G14 GA402RJ"),
        ("LENOVO", "82JU", "Legion 5 15ACH6H", "Lenovo Legion 5 15ACH6H"),
        ("Dell Inc.", "XPS 13 9310", "", "Dell XPS 13 9310"),
        ("HP", "HP Victus by HP Laptop 16-d0xxx", "", "HP Victus by HP Laptop 16-d0xxx"),
        ("Micro-Star International Co., Ltd.", "Katana GF66 11UE", "", "MSI Katana GF66 11UE"),
        ("To be filled by O.E.M.", "System Product Name", "", "This laptop"),
        ("", "", "", "This laptop"),
    ]
    for vendor, product, version, want in cases:
        w("sys/class/dmi/id/sys_vendor", vendor)
        w("sys/class/dmi/id/product_name", product)
        w("sys/class/dmi/id/product_version", version)
        assert device_name() == want, (vendor, product)
    assert client.get("/api/system").get_json()["device"] == "This laptop"


# ----------------------------------------------------------------- black box, history, repair report
CRASH_BOOT = "a" * 32
NOW_BOOT = "11111111222233334444555555555555"


def _fake_boots(monkeypatch, crash_end):
    from coolpilot.monitoring import crash_diagnostics
    boots = [
        {"index": 0, "boot_id": NOW_BOOT, "start": crash_end + 60, "end": crash_end + 600, "ending": "running", "minutes": 9},
        {"index": -1, "boot_id": CRASH_BOOT, "start": crash_end - 1800, "end": crash_end, "ending": "crash", "minutes": 30},
        {"index": -2, "boot_id": "b" * 32, "start": crash_end - 9000, "end": crash_end - 5000, "ending": "clean", "minutes": 66},
    ]
    monkeypatch.setattr(crash_diagnostics, "crash_history", lambda limit=30: boots)
    return boots


def _row(ts, boot, **kw):
    base = {"ts": ts, "boot": boot, "cpu_temp": 60.0, "cpu_mhz": 2500, "cpu_usage": 50.0, "load1": 4.0,
            "gpu_temp": 50.0, "gpu_w": 10.0, "gpu_state": "active", "ssd_temp": 40.0, "ram_temp": 45.0,
            "fan1": 2800, "fan2": 2700, "bat_w": 30.0, "bat_v": 15.0, "bat_pct": 80, "ac": 0,
            "profile": "quiet", "stability": 1}
    base.update(kw)
    return base


def test_blackbox_sample_reads_the_machine(client):
    from coolpilot.monitoring import blackbox
    sampler = blackbox.Sampler()
    s = sampler.sample()
    assert s["boot"] == NOW_BOOT and s["cpu_temp"] == 55.0
    assert s["fan1"] == 2800 and s["bat_w"] == 20.0 and s["ac"] == 0
    assert s["profile"] == "balanced" and s["stability"] == 0
    assert not any(k.startswith("pcie") for k in s)
    con = blackbox.connect()
    blackbox.record(con, s)
    assert con.execute("SELECT COUNT(*) FROM samples").fetchone()[0] == 1


def test_blackbox_keeps_last_two_minutes_of_a_crash(client, monkeypatch):
    import time
    from coolpilot.monitoring import blackbox
    end = time.time() - 3600
    _fake_boots(monkeypatch, end)
    con = blackbox.connect()
    for i in range(300):  # 10 minutes of the crashed session, every 2 s, getting hotter
        blackbox.record(con, _row(end - 600 + i * 2, CRASH_BOOT, cpu_temp=60 + i * 0.1))
    assert blackbox.capture_crashes(con) == 1
    assert blackbox.capture_crashes(con) == 0          # only once per crash
    d = client.get(f"/api/blackbox/crashes/{CRASH_BOOT}").get_json()
    assert 55 <= len(d["samples"]) <= 62                # the last CRASH_WINDOW seconds
    assert d["summary"]["cpu_temp_max"] == round(60 + 299 * 0.1, 1)
    assert d["summary"]["stability"] is True and "pcie_err_delta" not in d["summary"]
    ev = client.get("/api/blackbox/crashes").get_json()["crashes"]
    assert len(ev) == 1 and ev[0]["recorded"] and ev[0]["boot"] == CRASH_BOOT
    assert client.get("/api/blackbox/crashes/" + "c" * 32).status_code == 404
    assert client.get("/api/blackbox/crashes/../../etc").status_code in (404, 405)


def test_history_rollup_buckets_and_crash_markers(client, monkeypatch):
    import time
    from coolpilot.monitoring import blackbox
    now = time.time() // 60 * 60
    _fake_boots(monkeypatch, now - 1200)
    con = blackbox.connect()
    for i in range(600):  # 20 minutes
        blackbox.record(con, _row(now - 1200 + i * 2, NOW_BOOT, cpu_temp=50 + (i % 30)))
    blackbox.rollup(con, until=now)
    assert con.execute("SELECT COUNT(*) FROM minutes").fetchone()[0] == 20
    h = client.get("/api/history?range=6h").get_json()
    assert h["bucket"] == 60 and len(h["points"]) == 20
    p = h["points"][0]
    assert p["cpu_max"] == 79.0 and 60 < p["cpu"] < 70 and p["stab"] == 1
    assert [c["boot"] for c in h["crashes"]] == [CRASH_BOOT]
    assert client.get("/api/history?range=1y").status_code == 400


def test_blackbox_prune_and_toggle(client):
    import time
    from coolpilot.monitoring import blackbox
    con = blackbox.connect()
    blackbox.record(con, _row(time.time() - 10 * 86400, NOW_BOOT))
    blackbox.record(con, _row(time.time(), NOW_BOOT))
    blackbox.prune(con)
    assert con.execute("SELECT COUNT(*) FROM samples").fetchone()[0] == 1
    assert client.post("/api/blackbox", json={"enabled": False}).get_json()["enabled"] is False
    assert client.get("/api/blackbox").get_json()["samples"] == 1
    assert client.post("/api/blackbox/seen", json={"boot": "nope"}).status_code == 400
    assert client.post("/api/blackbox/seen", json={"boot": CRASH_BOOT}).get_json()["seen"] == CRASH_BOOT


def test_crash_history_dispatches_on_journalctl_presence(monkeypatch):
    """No journalctl on this init system (e.g. OpenRC) -> use the black box's
    own data instead of the (empty-anyway) journal-backed path, and vice versa."""
    from coolpilot.monitoring import blackbox, crash_diagnostics
    calls = {"blackbox": 0, "journal": 0}
    monkeypatch.setattr(blackbox, "boots_from_samples",
                        lambda limit=30: calls.__setitem__("blackbox", calls["blackbox"] + 1) or [])
    monkeypatch.setattr(crash_diagnostics, "_list_boots", lambda: calls.__setitem__("journal", calls["journal"] + 1) or [])

    monkeypatch.setattr(crash_diagnostics.shutil, "which", lambda name: None)
    crash_diagnostics.crash_history()
    assert calls == {"blackbox": 1, "journal": 0}

    monkeypatch.setattr(crash_diagnostics.shutil, "which", lambda name: "/usr/bin/journalctl")
    crash_diagnostics.crash_history()
    assert calls == {"blackbox": 1, "journal": 1}


def test_boots_from_samples_without_journalctl(client, monkeypatch):
    """The same boot/crash classification crash_diagnostics.crash_history() normally gets
    from journalctl, built instead from the black box's own minutes/samples
    and the clean-shutdown marker a SIGTERM handler writes."""
    import time
    from coolpilot.monitoring import blackbox, crash_diagnostics
    monkeypatch.setattr(crash_diagnostics.shutil, "which", lambda name: None)
    now = time.time() // 60 * 60
    CLEAN_BOOT = "c" * 32
    con = blackbox.connect()
    for i in range(3):
        blackbox.record(con, _row(now - 10000 + i * 2, CLEAN_BOOT))
    blackbox.rollup(con, until=now - 9000)
    blackbox.mark_clean_shutdown(CLEAN_BOOT, now - 9000)
    for i in range(3):
        blackbox.record(con, _row(now - 5000 + i * 2, CRASH_BOOT))  # no shutdown marker -> crash
    blackbox.rollup(con, until=now - 4000)
    blackbox.record(con, _row(now - 10, NOW_BOOT))  # still running, no rolled-up minute yet

    boots = crash_diagnostics.crash_history()
    assert [b["boot_id"] for b in boots] == [NOW_BOOT, CRASH_BOOT, CLEAN_BOOT]  # newest first
    by_id = {b["boot_id"]: b for b in boots}
    assert by_id[NOW_BOOT]["ending"] == "running" and by_id[NOW_BOOT]["index"] == 0
    assert by_id[CRASH_BOOT]["ending"] == "crash" and by_id[CRASH_BOOT]["index"] == -1
    assert by_id[CLEAN_BOOT]["ending"] == "clean" and by_id[CLEAN_BOOT]["index"] == -2


def test_boots_from_samples_empty_without_db(monkeypatch):
    from coolpilot.monitoring import blackbox, crash_diagnostics
    monkeypatch.setattr(crash_diagnostics.shutil, "which", lambda name: None)
    assert crash_diagnostics.crash_history() == []
    assert blackbox.boots_from_samples() == []


def test_machine_checks_falls_back_to_dmesg_without_journalctl(monkeypatch):
    from coolpilot.monitoring import repair_report

    def fake_run(cmd, **kw):
        class R:
            stdout = ""
        if cmd[0] == "journalctl":
            raise FileNotFoundError("no journalctl")
        if cmd[0] == "dmesg":
            r = R()
            r.stdout = "2026-01-01T00:00:00 kernel: [Hardware Error]: something bad\nordinary line\n"
            return r
        raise AssertionError(cmd)
    monkeypatch.setattr(repair_report.subprocess, "run", fake_run)
    out = repair_report._machine_checks(30)
    assert out == {"checked": True, "count": 1, "examples": [out["examples"][0]], "current_boot_only": True}


def test_repair_report(client, monkeypatch):
    import os
    import time
    from coolpilot.monitoring import blackbox, crash_diagnostics
    end = time.time() - 3600
    _fake_boots(monkeypatch, end)
    con = blackbox.connect()
    for i in range(60):
        blackbox.record(con, _row(end - 120 + i * 2, CRASH_BOOT))
    blackbox.capture_crashes(con)
    # a crash-test log that ended when the session crashed
    os.makedirs(crash_diagnostics.LOGS, exist_ok=True)
    start = time.localtime(end - 300)
    name = time.strftime("%Y%m%d-%H%M%S", start) + "-ram.log"
    with open(os.path.join(crash_diagnostics.LOGS, name), "w") as f:
        f.write("header\n" + time.strftime("%H:%M:%S", time.localtime(end - 5)) + ".0 ram 60\n")
    client.post("/api/report/symptoms", json={"symptoms": "Freezes when lifted under load."})
    r = client.get("/api/report").get_json()
    assert r["device"]["name"] == "ASUS TUF Gaming A15 FA507NVR" and r["device"]["serial"] == "TESTSERIAL123"
    assert r["symptoms"] == "Freezes when lifted under load."
    assert r["summary"]["crashes"] == 1 and r["summary"]["sessions"] == 2 and r["summary"]["recorded_crashes"] == 1
    assert r["crashes"][0]["summary"]["cpu_temp_max"] == 60.0
    assert "pcie" not in r
    assert [t["result"] for t in r["tests"]] == ["crashed"]
    assert r["machine_checks"]["checked"] is False       # no journalctl in the test sandbox
    # the owner can mark a session as an intentional power-off: it stops counting as a crash
    assert client.post("/api/report/exclude", json={"boot": "x"}).status_code == 400
    client.post("/api/report/exclude", json={"boot": CRASH_BOOT, "excluded": True})
    r = client.get("/api/report?days=14").get_json()
    assert r["summary"]["crashes"] == 0 and r["summary"]["excluded"] == 1 and r["crashes"] == []
    assert [t["result"] for t in r["tests"]] != ["crashed"]
    client.post("/api/report/exclude", json={"boot": CRASH_BOOT, "excluded": False})
    assert client.get("/api/report?days=14").get_json()["summary"]["crashes"] == 1
    assert client.get("/api/report?days=7").status_code == 400
    os.remove(os.path.join(crash_diagnostics.LOGS, name))


# ----------------------------------------------------------------- charge to 100% once
BAT = "sys/class/power_supply/BAT1"


def test_charge_full_once_lifts_and_restores(client):
    from conftest import w
    from coolpilot.tuning import charge_limit
    client.post("/api/settings/charge_limit", json={"value": 80})
    st = client.post("/api/battery/full-once", json={"enabled": True}).get_json()
    assert st["active"] and st["back_to"] == 80
    assert read(f"{BAT}/charge_control_end_threshold") == "100"
    w(f"{BAT}/capacity", 97)
    assert charge_limit.tick() is None                          # not full yet
    w(f"{BAT}/capacity", 100)
    assert charge_limit.tick() == "full"
    assert read(f"{BAT}/charge_control_end_threshold") == "80"
    assert client.get("/api/battery/full-once").get_json()["last"]["reason"] == "full"


def test_charge_full_once_survives_reapply_and_times_out(client):
    import time
    from coolpilot.tuning import charge_limit, profiles
    client.post("/api/stability", json={"enabled": True})             # Stability sets 80 %
    assert read(f"{BAT}/charge_control_end_threshold") == "80"
    client.post("/api/battery/full-once", json={"enabled": True})
    profiles.apply_boot(reapply=True)                                  # e.g. charger plugged in
    assert read(f"{BAT}/charge_control_end_threshold") == "100"
    assert charge_limit.tick(now=time.time() + 25 * 3600) == "timeout"
    assert read(f"{BAT}/charge_control_end_threshold") == "80"        # back to Stability's limit


def test_charge_full_once_cancel_and_manual_override(client):
    client.post("/api/settings/charge_limit", json={"value": 70})
    client.post("/api/battery/full-once", json={"enabled": True})
    client.post("/api/battery/full-once", json={"enabled": False})
    assert read(f"{BAT}/charge_control_end_threshold") == "70"
    client.post("/api/battery/full-once", json={"enabled": True})
    client.post("/api/settings/charge_limit", json={"value": 90})     # picking a limit by hand ends it
    st = client.get("/api/battery/full-once").get_json()
    assert st["active"] is False and read(f"{BAT}/charge_control_end_threshold") == "90"


def test_charge_full_once_without_charge_limit(client):
    import os
    from conftest import ROOT
    os.remove(os.path.join(ROOT, BAT, "charge_control_end_threshold"))
    r = client.post("/api/battery/full-once", json={"enabled": True})
    assert r.status_code == 400 and "doesn't support" in r.get_json()["error"]


# ----------------------------------------------------------------- charge limit sticks across reboot
def test_charge_limit_set_by_hand_survives_a_cold_boot(client):
    """Was resetting to 100% on every reboot unless the user also had a boot
    profile set - charge_limit had no persistence of its own, unlike fan mode."""
    from conftest import w
    from coolpilot.tuning import config_store, profiles
    client.post("/api/settings/charge_limit", json={"value": 80})
    assert config_store.config().get("boot_profile") is None  # no boot profile - nothing else would apply it
    w(f"{BAT}/charge_control_end_threshold", 100)  # the firmware forgot it, like a real cold boot
    results = profiles.apply_boot()
    assert results["charge_limit"] == "ok"
    assert read(f"{BAT}/charge_control_end_threshold") == "80"


def test_charge_limit_from_a_profile_also_sticks_but_not_from_an_unrelated_one(client):
    from conftest import w
    from coolpilot.tuning import config_store, profiles
    client.post("/api/settings/charge_limit", json={"value": 60})
    client.post("/api/profiles", json={"name": "Trip", "description": ""})  # snapshots charge_limit=60
    client.post("/api/profiles/Quiet/apply")  # doesn't mention charge_limit - leaves it alone
    assert config_store.config().get("charge_limit_boot") == 60
    assert read(f"{BAT}/charge_control_end_threshold") == "60"

    client.post("/api/settings/charge_limit", json={"value": 100})  # pick a different value by hand
    client.post("/api/profiles/Trip/apply")  # Trip's saved 60% overrides the hand-picked one, and sticks
    assert config_store.config().get("charge_limit_boot") == 60
    assert read(f"{BAT}/charge_control_end_threshold") == "60"

    w(f"{BAT}/charge_control_end_threshold", 100)  # the firmware forgot it, like a real cold boot
    profiles.apply_boot()
    assert read(f"{BAT}/charge_control_end_threshold") == "60"


def test_charge_limit_boot_defers_to_charge_once_and_stability(client):
    from coolpilot.tuning import charge_limit, config_store
    client.post("/api/settings/charge_limit", json={"value": 70})
    client.post("/api/battery/full-once", json={"enabled": True})
    assert charge_limit.enforce_boot_limit() == {}                     # "100% once" wins, untouched
    assert read(f"{BAT}/charge_control_end_threshold") == "100"
    client.post("/api/battery/full-once", json={"enabled": False})

    client.post("/api/stability", json={"enabled": True})         # Stability manages charge_limit
    assert charge_limit.enforce_boot_limit() == {}                     # Stability's own apply() already did it
    assert read(f"{BAT}/charge_control_end_threshold") == "80"    # Stability's recommended value
    client.post("/api/stability", json={"enabled": False})
    assert read(f"{BAT}/charge_control_end_threshold") == "70"    # back to the hand-picked limit
    assert config_store.config().get("charge_limit_boot") == 70       # untouched by Stability turning on/off


# ----------------------------------------------------------------- lightweight status + CLI
def test_status_is_cheap_and_complete(client):
    s = client.get("/api/status").get_json()
    assert s["device"] == "ASUS TUF Gaming A15 FA507NVR" and s["profile"] == "balanced"
    assert s["cpu_temp"] == 55.0 and s["fans"] == [2800, 2700] and s["battery"] == 77
    assert s["stability"] is False and s["full_once"] is False and s["charge_limit"] == 100


def test_cli_bar_json_formatting():
    from coolpilot import cli
    s = {"device": "X", "profile": "quiet", "stability": True, "cpu_temp": 51.6, "cpu_mhz": 1500,
         "gpu_state": "suspended", "fans": [3000, 2900], "fan_mode": "stability", "battery": 80,
         "ac": False, "charge_limit": 80, "full_once": False, "new_crash": True}
    out = cli.bar_json(s)
    assert out["text"] == "⚠ 󰈐 52°" and out["class"] == ["active", "crash"]
    assert "Stability mode: ON" in out["tooltip"] and "GPU asleep" in out["tooltip"]
    assert cli.bar_json(None, "down")["class"] == "error"


def test_cli_end_to_end_against_a_live_server(monkeypatch, capsys):
    import os
    import threading
    from werkzeug.serving import make_server
    from coolpilot import cli
    from coolpilot.app import create_app
    dist = os.environ["COOLPILOT_DIST"]
    os.makedirs(dist, exist_ok=True)
    with open(f"{dist}/index.html", "w") as f:
        f.write("<html><head></head><body></body></html>")
    srv = make_server("127.0.0.1", 0, None)
    port = srv.server_port
    srv.server_close()
    monkeypatch.setenv("COOLPILOT_EXTRA_HOSTS", f"127.0.0.1:{port}")
    srv = make_server("127.0.0.1", port, create_app("test-token"), threaded=True)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    monkeypatch.setattr(cli, "BASE", f"http://127.0.0.1:{port}")
    try:
        assert cli.cmd(["stability", "on"]) == 0
        assert read("sys/firmware/acpi/platform_profile") == "quiet"
        assert cli.cmd(["mode", "next"]) == 0                        # quiet -> balanced
        assert read("sys/firmware/acpi/platform_profile") == "balanced"
        assert cli.cmd(["charge", "full"]) == 0
        assert read(f"{BAT}/charge_control_end_threshold") == "100"
        assert cli.cmd(["fans", "stability"]) == 0
        assert read("sys/class/hwmon/hwmon9/pwm1_enable") == "1"
        assert cli.cmd(["gaming"]) == 0
        assert read("sys/firmware/acpi/platform_profile") == "performance"
        assert cli.cmd(["stability", "on"]) == 0
        capsys.readouterr()
        assert cli.cmd(["bar"]) == 0
        assert '"class": ["active"]' in capsys.readouterr().out
        assert cli.cmd(["status"]) == 0 and "Stability mode: ON" in capsys.readouterr().out
        try:
            cli.cmd(["profile", "Nope"])
            raise AssertionError("expected an error")
        except cli.CliError as e:
            assert "no profile called" in str(e)
    finally:
        srv.shutdown()
    monkeypatch.setattr(cli, "BASE", "http://127.0.0.1:1")                # nothing listening
    capsys.readouterr()
    assert cli.cmd(["bar"]) == 0 and '"class": "error"' in capsys.readouterr().out


# ----------------------------------------------------------------- Gaming mode + charger-aware factory defaults
def test_gaming_mode_uses_the_highest_allowed_limits(client):
    from coolpilot.hw import fans
    client.post("/api/stability", json={"enabled": True})
    res = client.post("/api/profiles/Gaming/apply").get_json()["results"]
    assert read("sys/firmware/acpi/platform_profile") == "performance"
    assert read("sys/devices/system/cpu/cpu0/cpufreq/boost") == "1"
    assert read(f"{ARM}/ppt_pl1_spl/current_value") == "80" and res["ppt_pl1"] == "ok"
    assert read(f"{ARM}/nv_dynamic_boost/current_value") == "25"
    assert read(f"{ARM}/nv_temp_target/current_value") == "87"
    assert read("sys/class/hwmon/hwmon9/pwm1_enable") == "1"
    assert read("sys/class/hwmon/hwmon9/pwm1_auto_point1_pwm") == str(fans.PRESETS["cool"][0][1])
    assert client.get("/api/stability").get_json()["on"] is False       # Gaming ends Stability mode


def test_gaming_mode_on_battery(client):
    from coolpilot.tuning import profiles
    _on_battery_limits()
    res = client.post("/api/profiles/Gaming/apply").get_json()["results"]
    assert read(f"{ARM}/ppt_pl1_spl/current_value") == "65"               # battery maximum
    assert res["gpu_dynamic_boost"].startswith("skipped")               # locked to 0 W on battery
    assert all(profiles.is_ok(v) for v in res.values()), res


def test_factory_defaults_follow_the_charger(client):
    from conftest import w
    from coolpilot.tuning import profiles
    client.post("/api/reset", json={})                                   # on battery in the fake tree
    assert read("sys/firmware/acpi/platform_profile") == "balanced"
    w("sys/class/power_supply/ACAD/online", 1)                           # plug in
    profiles.apply_boot(reapply=True)                                    # what the udev rule triggers
    assert read("sys/firmware/acpi/platform_profile") == "performance"
    w("sys/class/power_supply/ACAD/online", 0)                           # unplug
    profiles.apply_boot(reapply=True)
    assert read("sys/firmware/acpi/platform_profile") == "balanced"


# ----------------------------------------------------------------- desktop alerts
@pytest.fixture
def shown(monkeypatch):
    """Capture alerts instead of showing them on a desktop."""
    from coolpilot.monitoring import alerts
    out = []
    monkeypatch.setattr(alerts, "_deliver_later", lambda a: out.append(a))
    return out


def test_alert_settings_roundtrip_and_validation(client):
    a = client.get("/api/alerts").get_json()
    assert a["enabled"] is True and {i["kind"] for i in a["items"]} == {"cpu_hot", "battery_low", "stability_off", "crash"}
    a = client.post("/api/alerts", json={"items": {"cpu_hot": {"threshold": 85}, "crash": {"enabled": False}}}).get_json()
    items = {i["kind"]: i for i in a["items"]}
    assert items["cpu_hot"]["threshold"] == 85 and items["crash"]["enabled"] is False
    assert client.post("/api/alerts", json={"enabled": False}).get_json()["enabled"] is False
    for bad in ({"items": {"cpu_hot": {"threshold": 200}}}, {"items": {"nope": {}}},
                {"items": {"crash": {"threshold": 5}}}, {"enabled": "yes"}):
        assert client.post("/api/alerts", json=bad).status_code == 400, bad


def test_cpu_hot_alert_needs_a_few_hot_readings_and_rearms(client, shown):
    from coolpilot.monitoring import alerts
    wt = alerts.Watcher()
    for i in range(2):
        wt.check({"cpu_temp": 95, "stability": 1}, now=1000 + i * 2)
    assert shown == []                                        # a short spike isn't enough
    wt.check({"cpu_temp": 95, "stability": 1}, now=1004)
    assert [a["kind"] for a in shown] == ["cpu_hot"] and shown[0]["critical"]
    for i in range(10):                                       # stays hot: no repeats
        wt.check({"cpu_temp": 96, "stability": 1}, now=1006 + i * 2)
    assert len(shown) == 1
    wt.check({"cpu_temp": 70, "stability": 1}, now=2000)      # cooled down...
    for i in range(3):                                        # ...and hot again after the cooldown
        wt.check({"cpu_temp": 95, "stability": 1}, now=2002 + i * 2)
    assert len(shown) == 2


def _bat(pct, ac=False):
    """A reading in the shape the black box Sampler really produces (flat bat_pct + ac)."""
    return {"bat_pct": pct, "ac": 1 if ac else 0, "stability": 1}


def test_battery_alert_reads_what_the_black_box_sampler_produces(client, shown, monkeypatch):
    """The watcher is fed Sampler.sample(), not sensors.snapshot(): guard the key names."""
    from coolpilot.monitoring import alerts, blackbox
    sample = blackbox.Sampler().sample()
    assert "bat_pct" in sample and "ac" in sample
    sample.update(bat_pct=12, ac=0)
    alerts.Watcher().check(sample, now=1000)
    assert [a["kind"] for a in shown] == ["battery_low"]


def test_battery_low_alert_once_per_discharge_and_rearms(client, shown):
    from coolpilot.monitoring import alerts
    client.post("/api/alerts", json={"items": {"battery_low": {"threshold": 25}}})
    wt = alerts.Watcher()
    wt.check(_bat(40), now=1000)
    wt.check(_bat(26), now=1002)
    assert shown == []                                         # still above the chosen level
    wt.check(_bat(25), now=1004)
    assert [a["kind"] for a in shown] == ["battery_low"] and shown[0]["critical"]
    for i, p in enumerate((24, 20, 18, 12)):                   # keeps draining: no repeats yet
        wt.check(_bat(p), now=1006 + i * 2)
    assert len(shown) == 1
    wt.check(_bat(10), now=1020)                               # still unplugged at 10%: final warning
    assert len(shown) == 2 and shown[1]["critical"] and "10%" in shown[1]["title"]
    wt.check(_bat(8), now=1022)                                # no repeats below 10%
    assert len(shown) == 2
    wt.check(_bat(8, ac=True), now=2000)                       # plugged in -> both re-armed
    wt.check(_bat(23), now=2002)                               # unplugged and low again
    assert len(shown) == 3


def test_battery_low_alert_is_critical_at_10_and_ignores_charger_and_no_battery(client, shown):
    from coolpilot.monitoring import alerts
    wt = alerts.Watcher()
    wt.check(_bat(12, ac=True), now=1000)                      # on the charger: quiet
    wt.check(_bat(9, ac=True), now=1002)
    wt.check({"stability": 1}, now=1004)                       # no battery at all: quiet
    wt.check({"bat_pct": None, "ac": 0, "stability": 1}, now=1006)
    assert shown == []
    wt.check(_bat(9), now=1008)
    assert len(shown) == 1 and shown[0]["critical"] and "9%" in shown[0]["title"]
    wt.check(_bat(8), now=1010)                                # already <=10% on first alert: no duplicate
    assert len(shown) == 1


def test_battery_alert_gets_through_omarchy_fullscreen(monkeypatch, tmp_path):
    from coolpilot.monitoring import alerts
    monkeypatch.setattr(alerts.shutil, "which", lambda t: f"/usr/bin/{t}")
    monkeypatch.setattr(alerts, "OMARCHY_SHELL", str(tmp_path))
    cmds = {c[0]: c for c in alerts._commands("Low", "Plug in", True, bypass_quiet=True)}
    assert cmds["notify-send"][2] == "notify-send"
    assert "notify-send" in cmds["gdbus"] and "CoolPilot" not in cmds["busctl"]
    assert alerts._commands("Hot", "x", True)[0][2] == "CoolPilot"
    monkeypatch.setattr(alerts, "OMARCHY_SHELL", str(tmp_path / "missing"))
    assert alerts._commands("Low", "Plug in", True, bypass_quiet=True)[0][2] == "CoolPilot"


def test_alert_commands_timeout_and_urgency(monkeypatch):
    from coolpilot.monitoring import alerts
    monkeypatch.setattr(alerts.shutil, "which", lambda t: f"/usr/bin/{t}")
    crit = {c[0]: c for c in alerts._commands("Low", "Plug in", True)}
    norm = {c[0]: c for c in alerts._commands("Info", "Hello", False)}
    assert ["-u", "critical", "-t", "0"] == crit["notify-send"][5:9]
    assert ["-u", "normal", "-t", str(alerts.SHOW_MS)] == norm["notify-send"][5:9]
    assert crit["gdbus"][-1] == "0" and norm["gdbus"][-1] == str(alerts.SHOW_MS)
    assert crit["busctl"][-1] == "0" and norm["busctl"][-1] == str(alerts.SHOW_MS)


def test_battery_low_threshold_validation_and_switch(client, shown):
    from coolpilot.monitoring import alerts
    for bad in (4, 51, "20", True):
        assert client.post("/api/alerts", json={"items": {"battery_low": {"threshold": bad}}}).status_code == 400, bad
    client.post("/api/alerts", json={"items": {"battery_low": {"enabled": False}}})
    alerts.Watcher().check(_bat(10), now=1000)
    assert shown == []


def test_stability_off_alert_only_on_a_change(client, shown):
    from coolpilot.monitoring import alerts
    wt = alerts.Watcher()
    wt.check({"stability": 0}, now=1000)                      # already off at startup: quiet
    wt.check({"stability": 1}, now=1002)
    wt.check({"stability": 0}, now=1004)
    assert [a["kind"] for a in shown] == ["stability_off"]


def test_alerts_respect_the_switches(client, shown):
    from coolpilot.monitoring import alerts
    client.post("/api/alerts", json={"items": {"stability_off": {"enabled": False}}})
    wt = alerts.Watcher()
    wt.check({"stability": 1}, now=1000)
    wt.check({"stability": 0}, now=1002)
    assert shown == []
    client.post("/api/alerts", json={"enabled": False, "items": {"stability_off": {"enabled": True}}})
    for i in range(5):
        wt.check({"cpu_temp": 99, "stability": i % 2}, now=2000 + i * 2)
    assert shown == []                                        # everything off


def test_crash_alert_once_per_crash(client, shown):
    import time
    from coolpilot.monitoring import alerts
    from coolpilot.tuning import config_store
    wt = alerts.Watcher()
    event = {"boot": CRASH_BOOT, "end": time.time() - 300}
    assert wt.crash(event)["kind"] == "crash"
    assert wt.crash(event) is None                             # not again after a restart of the service
    assert wt.crash({"boot": "c" * 32, "end": time.time() - 3 * 86400}) is None   # too old
    config_store.update_config(crash_seen="d" * 32)
    assert wt.crash({"boot": "d" * 32, "end": time.time()}) is None             # already looked at it
    assert client.get("/api/alerts").get_json()["recent"][0]["kind"] == "crash"


def test_alert_delivery_uses_each_users_session_bus(client, monkeypatch, tmp_path):
    import os
    from coolpilot.monitoring import alerts
    from coolpilot.desktop import session
    for uid in ("1000", "120"):                                # a user and a login-screen account
        (tmp_path / uid).mkdir()
        (tmp_path / uid / "bus").touch()
    monkeypatch.setattr(session, "RUN_USER", str(tmp_path))
    monkeypatch.setattr(os, "geteuid", lambda: 0)
    assert [u for u, _ in alerts.sessions()] == [1000]
    calls = []

    class Done:
        returncode = 0
    monkeypatch.setattr(alerts.shutil, "which", lambda t: f"/usr/bin/{t}" if t == "busctl" else None)
    monkeypatch.setattr(session.pwd, "getpwuid", lambda uid: type("P", (), {"pw_dir": "/home/u", "pw_gid": 1000})())
    monkeypatch.setattr(session.subprocess, "run", lambda cmd, **kw: calls.append((cmd, kw)) or Done())
    r = alerts.deliver("Title", "Body")
    assert r == {"sent": 1, "via": ["busctl"]}
    cmd, kw = calls[0]
    assert cmd[:3] == ["busctl", "--user", "call"] and "Title" in cmd
    assert kw["user"] == 1000 and kw["env"]["DBUS_SESSION_BUS_ADDRESS"] == f"unix:path={tmp_path}/1000/bus"


# ----------------------------------------------------------------- backup / restore
def test_backup_roundtrip(client):
    from coolpilot.tuning import config_store
    client.post("/api/profiles", json={"name": "Lectures", "description": "quiet"})
    client.post("/api/stability/config", json={"items": {"cpu_max_mhz": {"value": 2500}}})
    client.post("/api/alerts", json={"items": {"cpu_hot": {"threshold": 88}}})
    client.post("/api/profiles/Lectures/boot", json={"enabled": True})
    config_store.update_config(charge_full_once={"since": 1}, crash_seen="e" * 32)
    data = client.get("/api/backup").get_json()
    assert data["format"] == "coolpilot-backup" and "Lectures" in data["profiles"]
    assert "charge_full_once" not in data["preferences"] and "crash_seen" not in data["preferences"]
    assert "_before_stability" not in data["profiles"]

    client.post("/api/reset", json={"delete_profiles": True})
    client.post("/api/alerts", json={"items": {"cpu_hot": {"threshold": 95}}})
    info = client.post("/api/backup/inspect", json={"data": data}).get_json()
    assert info["profiles"] == ["Lectures"] and info["warnings"] == []
    r = client.post("/api/backup/restore", json={"data": data}).get_json()
    assert r["restored"] == ["profiles", "stability", "preferences"]
    names = [p["name"] for p in client.get("/api/profiles").get_json()["profiles"]]
    assert "Lectures" in names
    stab = {i["key"]: i for i in client.get("/api/stability").get_json()["items"]}
    assert stab["cpu_max_mhz"]["value"] == 2500
    assert {i["kind"]: i for i in client.get("/api/alerts").get_json()["items"]}["cpu_hot"]["threshold"] == 88
    assert config_store.config()["boot_profile"] == "Lectures"


def test_restore_turns_stability_on_like_the_backup(client):
    client.post("/api/stability", json={"enabled": True})
    data = client.get("/api/backup").get_json()
    client.post("/api/stability", json={"enabled": False})
    assert read("sys/firmware/acpi/platform_profile") == "balanced"
    client.post("/api/backup/restore", json={"data": data})
    assert client.get("/api/stability").get_json()["on"] is True
    assert read("sys/firmware/acpi/platform_profile") == "quiet"
    client.post("/api/stability", json={"enabled": False})         # and it can still restore
    assert read("sys/firmware/acpi/platform_profile") == "balanced"


def test_restore_only_some_parts(client):
    client.post("/api/profiles", json={"name": "Mine"})
    client.post("/api/alerts", json={"enabled": False})
    data = client.get("/api/backup").get_json()
    client.post("/api/reset", json={"delete_profiles": True})
    client.post("/api/alerts", json={"enabled": True})
    client.post("/api/backup/restore", json={"data": data, "parts": ["profiles"]})
    assert "Mine" in [p["name"] for p in client.get("/api/profiles").get_json()["profiles"]]
    assert client.get("/api/alerts").get_json()["enabled"] is True   # preferences not touched
    assert client.post("/api/backup/restore", json={"data": data, "parts": []}).status_code == 400


def test_backup_rejects_bad_files_and_drops_bad_values(client):
    for bad in (None, {"format": "other"}, {"format": "coolpilot-backup", "version": 99}, [1, 2]):
        assert client.post("/api/backup/inspect", json={"data": bad}).status_code == 400, bad
    data = {"format": "coolpilot-backup", "version": 1, "profiles": {
        "Good": {"settings": {"platform_profile": "quiet", "ppt_pl1": 40, "cpu_boost": False, "epp": "__default__"}},
        "Bad values": {"settings": {"ppt_pl1": "lots", "made_up": 1, "cpu_boost": "yes"},
                       "fans": {"1": {"custom": True, "points": [[1, 2]]}}},
        "Stability": {"settings": {}}, "_hidden": {"settings": {}}},
        "stability": {"items": {"cpu_max_mhz": {"value": -5, "enabled": False}, "nope": {}}},
        "preferences": {"boot_profile": "Missing one", "fan_mode": "turbo", "alerts": {"items": {"cpu_hot": {"threshold": 1}}}}}
    info = client.post("/api/backup/inspect", json={"data": data}).get_json()
    assert info["profiles"] == ["Bad values", "Good"]
    text = " | ".join(info["warnings"])
    for bit in ("ppt_pl1 skipped", "made_up skipped", "cpu_boost skipped", "fan 1 skipped", "built-in profile",
                "invalid name", "cpu_max_mhz value skipped", "unknown item nope", "alerts skipped"):
        assert bit in text, bit
    r = client.post("/api/backup/restore", json={"data": data}).get_json()
    assert any("isn't on this laptop" in w for w in r["warnings"])
    good = next(p for p in client.get("/api/profiles").get_json()["profiles"] if p["name"] == "Good")
    assert good["settings"] == {"platform_profile": "quiet", "ppt_pl1": 40, "cpu_boost": False, "epp": "__default__"}


def test_cli_export_and_import(client, monkeypatch, tmp_path, capsys):
    from coolpilot import cli
    calls = []

    def fake_api(method, path, body=None):
        calls.append((method, path, body))
        if path == "/backup":
            return client.get("/api/backup").get_json()
        return client.open(f"/api{path}", method=method, json=body).get_json()
    monkeypatch.setattr(cli, "api", fake_api)
    out = tmp_path / "b.json"
    assert cli.cmd(["export", str(out)]) == 0 and out.exists()
    assert cli.cmd(["import", str(out)]) == 0
    assert calls[-1][:2] == ("POST", "/backup/restore")
    assert "Settings restored" in capsys.readouterr().out
    assert cli.cmd(["alerts", "off"]) == 0 and client.get("/api/alerts").get_json()["enabled"] is False
