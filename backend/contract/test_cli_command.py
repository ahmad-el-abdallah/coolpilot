"""The `coolpilot` command, run as a program against a running service: its words, its exit codes and what it changes.

COOLPILOT_CONTRACT_CLI_CMD names the command under test (default: the Python one, `python -m coolpilot.cli`). The Python command asks
over TCP (COOLPILOT_PORT, the token it reads from the page), the C++ one over the socket (COOLPILOT_SOCKET); both are given.
Not named test_cli.py: backend/tests/test_cli.py tests the Python module in-process."""
import json
import os
import shlex
import subprocess
import sys
import time

import pytest

import faketree
from conftest import BACKEND, SOCKET_MODE, socket_path
from faketree import BIN, add_session, config, fake_hyprland, fake_tool, read, tool_calls, w

ICON = "\U000F0210"


def cli_command():
    cmd = os.environ.get("COOLPILOT_CONTRACT_CLI_CMD")
    return shlex.split(cmd) if cmd else [sys.executable, "-m", "coolpilot.cli"]


@pytest.fixture
def cli(client):
    """run(*args) -> (exit code, stdout, stderr), on the fake machine, with only the fake programs on the PATH."""
    if SOCKET_MODE and not os.environ.get("COOLPILOT_CONTRACT_CLI_CMD"):
        pytest.fail("on the socket this needs the C++ command: build cli/ and set COOLPILOT_CONTRACT_CLI_CMD=<path to coolpilot-cli>")
    os.makedirs(os.path.join(faketree.ROOT, "dist"), exist_ok=True)   # the Python command reads its token from the page
    with open(os.path.join(faketree.ROOT, "dist", "index.html"), "w") as f:
        f.write("<html><head></head><body></body></html>")

    def run(*args, env=None, port=None, socket=None):
        e = {"PATH": BIN, "HOME": faketree.CONF, "LANG": "C.UTF-8",
             "COOLPILOT_PORT": str(port or client.port), "COOLPILOT_SOCKET": socket or socket_path(client.port)}
        if "PYTHONPATH" in os.environ:
            e["PYTHONPATH"] = os.environ["PYTHONPATH"]
        e.update(env or {})
        r = subprocess.run(cli_command() + list(args), env=e, cwd=BACKEND, capture_output=True, timeout=60)
        return r.returncode, r.stdout.decode("utf-8"), r.stderr.decode("utf-8")
    return run


def ok(result):
    code, out, err = result
    assert code == 0, err
    return out


def fails(result, message):
    code, out, err = result
    assert code == 1 and out == "", (code, out, err)
    assert err == f"coolpilot: {message}\n", err


def status(client):
    return client.get("/api/status").get_json()


# ---- reading ----

def test_status_says_what_the_laptop_is_doing(cli, client):
    lines = ok(cli("status")).splitlines()
    assert lines[0] == f"CoolPilot · {status(client)['device']}"
    assert lines[1] == "Stability mode: off · Performance mode: Balanced"
    assert lines[2].startswith("CPU ") and " GHz · GPU " in lines[2]
    assert lines[3].startswith("Fans ") and lines[3].endswith(" rpm (default fan mode)")
    assert lines[4].startswith("Battery ") and "charge limit" in lines[4]


def test_status_json_is_the_service_answer(cli, client):
    data = json.loads(ok(cli("status", "--json")))
    now = client.get("/api/status?crash=1").get_json()
    assert set(data) == set(now) and data["device"] == now["device"] and data["profile"] == "balanced"


def test_text_is_utf8_whatever_the_locale(cli):
    code, out, err = cli("status", env={"LANG": "C", "LC_ALL": "C"})
    assert code == 0 and "CoolPilot · " in out, err
    bar = json.loads(ok(cli("bar", env={"LANG": "C", "LC_ALL": "C"})))
    assert bar["text"].startswith(ICON + " ")


def test_bar_is_one_json_line_like_the_bar_helper(cli, client):
    out = ok(cli("bar"))
    assert out.count("\n") == 1
    bar = json.loads(out)
    assert bar["class"] == "normal" and bar["alt"] == "balanced" and bar["text"].startswith(ICON + " ") and bar["text"].endswith("°")
    assert bar["tooltip"].endswith("\n\nLeft-click: open · Right-click: Stability on/off · Middle-click: next mode")


def test_bar_when_nothing_answers_is_still_json_and_exit_0(cli):
    code, out, err = cli("bar", port=1, socket="/nonexistent/coolpilot.sock")
    bar = json.loads(out)
    assert code == 0 and bar["class"] == "error" and bar["text"] == ICON + " !" and bar["tooltip"].startswith("CoolPilot: CoolPilot isn't running")


def test_a_service_that_is_not_there_is_exit_1(cli):
    code, out, err = cli("status", port=1, socket="/nonexistent/coolpilot.sock")
    assert code == 1 and out == "" and err.startswith("coolpilot: CoolPilot isn't running")


# ---- changing things ----

def test_stability_on_off_and_toggle(cli, client):
    assert ok(cli("stability", "on")) == "Stability mode on\n" and status(client)["stability"] is True
    assert ok(cli("stability", "off")) == "Stability mode off\n" and status(client)["stability"] is False
    assert ok(cli("stability")) == "Stability mode on\n"            # no word means toggle
    assert ok(cli("stability", "toggle")) == "Stability mode off\n" and status(client)["stability"] is False


def test_stability_needs_a_known_word(cli):
    fails(cli("stability", "maybe"), "usage: coolpilot stability on|off|toggle")


def test_mode_by_name_and_next(cli, client):
    assert ok(cli("mode", "silent")) == "Performance mode: Silent\n" and read("sys/firmware/acpi/platform_profile") == "quiet"
    assert ok(cli("mode", "turbo")) == "Performance mode: Turbo\n" and read("sys/firmware/acpi/platform_profile") == "performance"
    assert ok(cli("mode", "balanced")) == "Performance mode: Balanced\n"
    assert ok(cli("mode", "next")) == "Performance mode: Turbo\n"
    assert ok(cli("mode", "next")) == "Performance mode: Silent\n" and read("sys/firmware/acpi/platform_profile") == "quiet"


def test_mode_silent_is_low_power_where_there_is_no_quiet(cli):
    w("sys/firmware/acpi/platform_profile_choices", "low-power balanced performance")
    assert ok(cli("mode", "silent")) == "Performance mode: Silent\n" and read("sys/firmware/acpi/platform_profile") == "low-power"


def test_mode_needs_a_word(cli):
    fails(cli("mode"), "usage: coolpilot mode silent|balanced|turbo|next")
    code, out, err = cli("mode", "warp")      # the service says what it thinks of a mode it does not know
    assert code == 1 and err.startswith("coolpilot: ") and len(err) > len("coolpilot: ")


def test_fans(cli, client):
    assert ok(cli("fans", "performance")) == "Fans: performance\n" and config()["fan_mode"] == "performance"
    assert ok(cli("fans", "default")) == "Fans: default\n" and config()["fan_mode"] == "default"
    fails(cli("fans", "loud"), "usage: coolpilot fans default|stability|performance")
    fails(cli("fans"), "usage: coolpilot fans default|stability|performance")


def test_profiles_are_listed_and_applied_by_name_in_any_case(cli, client):
    names = ["Quiet work", "Café Büro", "Gaming", "Q? 100% #1"]
    for n in names:
        if n != "Gaming":
            assert client.post("/api/profiles", json={"name": n}).status_code == 200
    listing = ok(cli("profile")).splitlines()
    assert all(line[:2] in ("* ", "  ") for line in listing)
    assert [line[2:].replace("  (at boot)", "") for line in listing] == [p["name"] for p in client.get("/api/profiles").get_json()["profiles"]]
    assert ok(cli("profile", "quiet", "WORK")) == "Profile applied: Quiet work\n"
    assert ok(cli("profile", "Café", "Büro")) == "Profile applied: Café Büro\n"
    assert any(line == "* Café Büro" for line in ok(cli("profile")).splitlines())
    assert ok(cli("profile", "Q?", "100%", "#1")) == "Profile applied: Q? 100% #1\n"      # characters that mean something in a path
    fails(cli("profile", "nope"), "no profile called 'nope' (see: coolpilot profile)")


def test_the_boot_profile_is_marked(cli, client):
    client.post("/api/profiles", json={"name": "Mine"})
    client.post("/api/profiles/Mine/boot", json={"enabled": True})
    assert "  Mine  (at boot)" in ok(cli("profile")).splitlines()


def test_gaming_applies_the_gaming_profile(cli, client):
    assert ok(cli("gaming")) == "Profile applied: Gaming\n"
    assert any(line.startswith("* Gaming") for line in ok(cli("profile")).splitlines())


def test_charge_limit_and_charge_once(cli, client):
    assert ok(cli("charge", "70")) == "Charge limit: 70%\n" and read(faketree.BATTERY + "/charge_control_end_threshold") == "70"
    assert ok(cli("charge", "full")) == "Charging to 100% once — back to 70% when full\n"
    assert read(faketree.BATTERY + "/charge_control_end_threshold") == "100"
    assert ok(cli("charge", "cancel")) == "Charge-to-100% cancelled\n" and read(faketree.BATTERY + "/charge_control_end_threshold") == "70"
    fails(cli("charge"), "usage: coolpilot charge full|cancel|<20-100>")
    fails(cli("charge", "lots"), "usage: coolpilot charge full|cancel|<20-100>")


def test_a_refusal_from_the_service_is_its_own_words(cli, client):
    wanted = client.post("/api/settings/charge_limit", json={"value": 5}).get_json()["error"]
    fails(cli("charge", "5"), wanted)


def test_alerts_status_on_and_off(cli, client):
    lines = ok(cli("alerts")).splitlines()
    assert lines[0] == "Desktop alerts: on"
    items = client.get("/api/alerts").get_json()["items"]
    assert len(lines) == 1 + len(items)
    hot = next(i for i in items if "threshold" in i)
    assert f"  {'✓' if hot['enabled'] else '·'} {hot['label']} ({hot['threshold']} {hot['unit']})" in lines
    assert ok(cli("alerts", "off")) == "Desktop alerts off\n" and client.get("/api/alerts").get_json()["enabled"] is False
    assert ok(cli("alerts", "status")).splitlines()[0] == "Desktop alerts: off"
    assert ok(cli("alerts", "on")) == "Desktop alerts on\n"
    fails(cli("alerts", "sometimes"), "usage: coolpilot alerts [on|off|test]")


def test_alerts_test_without_a_desktop_says_why(cli):
    code, out, err = cli("alerts", "test")
    assert code == 1 and out == "" and err.startswith("coolpilot: test alert not shown: ")


def test_alerts_test_reports_where_it_was_shown(cli, client):
    uid, rundir, sig = add_session()
    fake_tool("notify-send")
    assert ok(cli("alerts", "test")) == "Test alert shown on 1 desktop(s) via notify-send\n"


# ---- displays ----

def test_display_lists_and_projects(cli, client):
    fake_hyprland()
    listing = ok(cli("display")).splitlines()
    shown = client.get("/api/monitors").get_json()["monitors"]
    assert len(listing) == len(shown) >= 1
    first = shown[0]
    assert listing[0].startswith(f"{first['number']} {first['name']} · {first['label']} · ")
    assert ok(cli("display", "extend")) == "Displays extended\n"
    fails(cli("display", "sideways"), "usage: coolpilot display [extend|duplicate|internal|external]")


# ---- settings in and out ----

def test_export_prints_and_saves_and_import_restores(cli, client, tmp_path):
    client.post("/api/profiles", json={"name": "Lectures"})
    printed = json.loads(ok(cli("export")))
    now = client.get("/api/backup").get_json()
    assert {k: v for k, v in printed.items() if k != "exported"} == {k: v for k, v in now.items() if k != "exported"}
    path = str(tmp_path / "mine.json")
    assert ok(cli("export", path)) == f"Settings saved to {path}\n"
    with open(path) as f:
        text = f.read()
    assert text.endswith("}\n") and json.loads(text)["profiles"] == printed["profiles"]
    client.post("/api/reset", json={"delete_profiles": True})
    assert "Lectures" not in [p["name"] for p in client.get("/api/profiles").get_json()["profiles"]]
    out = ok(cli("import", path))
    assert out.splitlines()[-1].startswith("Settings restored (profiles") and not out.splitlines()[-1].endswith("problems")
    assert "Lectures" in [p["name"] for p in client.get("/api/profiles").get_json()["profiles"]]


def test_import_of_a_file_that_is_not_there_or_not_json(cli, tmp_path):
    fails(cli("import"), "usage: coolpilot import <file>")
    code, out, err = cli("import", str(tmp_path / "missing.json"))
    assert code == 1 and err.startswith(f"coolpilot: can't read {tmp_path}/missing.json")
    bad = tmp_path / "bad.json"
    bad.write_text("{nope")
    code, out, err = cli("import", str(bad))
    assert code == 1 and err.startswith(f"coolpilot: can't read {bad}")


# ---- notification, open, help ----

def test_a_change_made_without_a_terminal_also_shows_a_notification(cli):
    log = fake_tool("notify-send")
    assert ok(cli("stability", "on", env={"DISPLAY": ":99"})) == "Stability mode on\n"
    for _ in range(50):
        if tool_calls("notify-send"):
            break
        time.sleep(0.1)
    assert tool_calls("notify-send") == ["-a CoolPilot CoolPilot Stability mode on"]


def test_no_notification_without_a_desktop(cli):
    fake_tool("notify-send")
    ok(cli("stability", "on"))
    time.sleep(0.5)
    assert tool_calls("notify-send") == []


def test_open_without_a_desktop_says_so(cli):
    code, out, err = cli("open")
    assert code == 1 and out == "" and err.startswith("coolpilot: no desktop here to open a window on")
    code, out, err = cli()                      # no word at all means open
    assert code == 1 and err.startswith("coolpilot: no desktop here to open a window on")


def test_help_lists_every_command(cli):
    for args in (("help",), ("--help",), ("-h",)):
        out = ok(cli(*args))
        for word in ("status", "bar", "stability", "mode", "fans", "profile", "gaming", "charge", "display", "alerts", "export", "import", "open", "help"):
            assert f"coolpilot {word}" in out, (args, word)


def test_an_unknown_command(cli):
    fails(cli("dance"), "unknown command 'dance' (see: coolpilot help)")


@pytest.mark.skipif(not SOCKET_MODE, reason="the Python command opens its own GTK window or a browser")
def test_open_starts_the_window_program(cli):
    log = fake_tool("fake-window")
    assert ok(cli("open", env={"WAYLAND_DISPLAY": "wayland-1", "COOLPILOT_WINDOW_CMD": os.path.join(BIN, "fake-window")})) == ""
    for _ in range(50):
        if tool_calls("fake-window") is not None and os.path.exists(log):
            break
        time.sleep(0.1)
    assert tool_calls("fake-window") == [""]
    fails(cli("open", "--browser", env={"WAYLAND_DISPLAY": "wayland-1"}), "usage: coolpilot open")
    fails(cli("open", env={"WAYLAND_DISPLAY": "wayland-1", "COOLPILOT_WINDOW_CMD": "/nonexistent/window"}), "couldn't start the CoolPilot window (coolpilot-window)")
