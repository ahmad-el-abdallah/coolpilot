"""Showing an alert on the desktop: the notification tools tried in order, the test button, and trying again for an alert nobody could see."""
import os
import tempfile
import time

import faketree
from faketree import BATTERY, add_session, fake_script, tool_calls, w

OMARCHY = tempfile.mkdtemp(prefix="coolpilot-contract-omarchy-")   # stands for /usr/share/omarchy/shell
SERVICE_ENV = {"COOLPILOT_BLACKBOX_INTERVAL": "0.1", "COOLPILOT_OMARCHY_SHELL": OMARCHY, "COOLPILOT_ALERT_RETRY_SECONDS": "0.5"}

CPU_TEMP = "sys/class/hwmon/hwmon5/temp1_input"
TEST_TITLE = "CoolPilot test alert"
TEST_BODY = "Desktop alerts work. You can change them on the Alerts page."


def _alerts(client):
    return client.get("/api/alerts").get_json()


def _wait(check, seconds=8):
    deadline = time.time() + seconds
    while time.time() < deadline:
        got = check()
        if got:
            return got
        time.sleep(0.05)
    return None


def test_the_test_button_uses_notify_send_first(client):
    add_session()
    fake_script("notify-send", "exit 0")
    fake_script("gdbus", "exit 0")
    r = client.post("/api/alerts/test").get_json()
    assert r == {"sent": 1, "via": ["notify-send"]}
    assert tool_calls("notify-send") == [f"-a CoolPilot -i coolpilot -u normal -t 15000 {TEST_TITLE} {TEST_BODY}"]
    assert tool_calls("gdbus") == []


def test_it_moves_on_to_gdbus_and_then_busctl_when_a_tool_fails(client):
    add_session()
    fake_script("notify-send", "exit 1")
    fake_script("gdbus", "exit 1")
    fake_script("busctl", "exit 0")
    r = client.post("/api/alerts/test").get_json()
    assert r == {"sent": 1, "via": ["busctl"]}
    assert len(tool_calls("notify-send")) == 1 and len(tool_calls("gdbus")) == 1
    assert tool_calls("gdbus") == [
        "call --session --dest org.freedesktop.Notifications --object-path /org/freedesktop/Notifications "
        f"--method org.freedesktop.Notifications.Notify CoolPilot 0 coolpilot {TEST_TITLE} {TEST_BODY} [] "
        "{'urgency': <byte 1>} 15000"]
    assert tool_calls("busctl") == [
        "--user call org.freedesktop.Notifications /org/freedesktop/Notifications org.freedesktop.Notifications Notify "
        f"susssasa{{sv}}i CoolPilot 0 coolpilot {TEST_TITLE} {TEST_BODY} 0 1 urgency y 1 15000"]


def test_gdbus_is_the_one_that_works(client):
    add_session()
    fake_script("notify-send", "exit 2")
    fake_script("gdbus", "exit 0")
    fake_script("busctl", "exit 0")
    assert client.post("/api/alerts/test").get_json() == {"sent": 1, "via": ["gdbus"]}
    assert tool_calls("busctl") == []


def test_no_tool_can_show_it(client):
    add_session()
    fake_script("notify-send", "exit 1")
    r = client.post("/api/alerts/test").get_json()
    assert r == {"sent": 0, "via": [], "error": "no desktop session could show it"}


def test_no_notification_tools_at_all(client):
    add_session()
    assert client.post("/api/alerts/test").get_json() == {"sent": 0, "via": [], "error": "no desktop session could show it"}


def test_no_logged_in_session(client):
    fake_script("notify-send", "exit 0")
    r = client.post("/api/alerts/test").get_json()
    assert r == {"sent": 0, "via": [], "error": "no logged-in desktop session found"}
    assert tool_calls("notify-send") == []


def test_the_state_says_how_many_desktops_and_which_tools(client):
    a = _alerts(client)
    assert a["desktops"] == 0 and a["tools"] == []
    add_session()
    fake_script("busctl", "exit 0")
    fake_script("notify-send", "exit 0")
    a = _alerts(client)
    assert a["desktops"] == 1 and a["tools"] == ["notify-send", "busctl"]


def test_the_test_button_does_not_add_to_the_recent_list(client):
    add_session()
    fake_script("notify-send", "exit 0")
    client.post("/api/alerts/test")
    assert _alerts(client)["recent"] == []


def _stability_off(client):
    client.post("/api/stability", json={"enabled": True})
    time.sleep(0.5)
    client.post("/api/stability", json={"enabled": False})


def _sent(client, kind):
    return _wait(lambda: [a for a in _alerts(client)["recent"] if a["kind"] == kind and a["sent"]])


def test_a_hot_cpu_is_shown_until_dismissed_marked_as_sent_and_shown_once(client):
    add_session()
    fake_script("notify-send", "exit 0")
    w(CPU_TEMP, 95000)
    got = _sent(client, "cpu_hot")
    assert got and len(got) == 1 and abs(got[0]["sent"] - time.time()) < 30
    time.sleep(1.5)                                            # several retry rounds: an alert that was shown is not shown again
    (call,) = tool_calls("notify-send")
    # on Omarchy only a low battery borrows the name that gets past quiet mode
    assert call.startswith("-a CoolPilot -i coolpilot -u critical -t 0 CPU is very hot: 95\u00b0C ")


def test_stability_off_is_a_normal_pop_up(client):
    add_session()
    fake_script("notify-send", "exit 0")
    _stability_off(client)
    assert _sent(client, "stability_off")
    (call,) = tool_calls("notify-send")
    assert call.startswith("-a CoolPilot -i coolpilot -u normal -t 15000 Stability mode is off ")


def _low_battery(client):
    client.post("/api/alerts", json={"items": {"battery_low": {"threshold": 25}}})
    w(f"{BATTERY}/capacity", 80)
    time.sleep(0.5)                                            # armed again
    w(f"{BATTERY}/capacity", 25)
    assert _sent(client, "battery_low")


def test_on_omarchy_a_low_battery_goes_through_its_own_app_name_to_get_past_quiet_mode(client):
    add_session()
    fake_script("notify-send", "exit 0")
    _low_battery(client)
    (call,) = tool_calls("notify-send")
    assert call.startswith("-a notify-send -i coolpilot -u critical -t 0 Battery low: 25% ")


def test_without_omarchy_a_low_battery_is_a_plain_coolpilot_alert(client):
    add_session()
    fake_script("notify-send", "exit 0")
    os.rmdir(OMARCHY)
    try:
        _low_battery(client)
    finally:
        os.mkdir(OMARCHY)
    (call,) = tool_calls("notify-send")
    assert call.startswith("-a CoolPilot -i coolpilot -u critical -t 0 Battery low: 25% ")


def test_an_alert_nobody_could_see_is_shown_when_a_desktop_turns_up(client):
    fake_script("notify-send", "exit 0")                       # no session yet
    _stability_off(client)
    got = _wait(lambda: [a for a in _alerts(client)["recent"] if a["kind"] == "stability_off"])
    assert got and got[0]["sent"] is None
    time.sleep(1.2)                                            # retried, still nobody there
    assert tool_calls("notify-send") == [] and _alerts(client)["recent"][0]["sent"] is None
    add_session()
    assert _sent(client, "stability_off")
    time.sleep(1.2)
    assert len(tool_calls("notify-send")) == 1


def test_a_notification_tool_that_hangs_does_not_stop_the_service_answering(client):
    add_session()
    fake_script("notify-send", "while :; do :; done")          # never ends: killed after 5 s
    _stability_off(client)
    assert _wait(lambda: [a for a in _alerts(client)["recent"] if a["kind"] == "stability_off"])
    slowest = 0
    for _ in range(10):
        t = time.time()
        client.get("/api/alerts")
        slowest = max(slowest, time.time() - t)
        time.sleep(0.1)
    assert slowest < 1.5
