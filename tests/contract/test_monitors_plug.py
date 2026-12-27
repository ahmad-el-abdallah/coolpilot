"""Plugging a monitor in or out: the arrangement remembered for the monitors that are connected now is put back, and if the only display that was on
goes away the others are switched on. The service looks at /sys/class/drm and the desktops' sockets every COOLPILOT_DISPLAY_WATCH_INTERVAL seconds."""
import os
import time

import pytest

import faketree
from faketree import fake_hyprland, hypr_monitor, hypr_plug, tool_calls

SERVICE_ENV = {"COOLPILOT_DISPLAY_WATCH_INTERVAL": "0.2", "COOLPILOT_DISPLAY_SETTLE_SECONDS": "0.5"}


def connectors(**status):
    for name, state in status.items():
        faketree.w(f"sys/class/drm/card1-{name}/status", state)


@pytest.fixture
def hypr(client):
    """Two screens, both plugged in, and a watcher that has looked at them (it waits for two equal looks, and the first only starts it)."""
    fake_hyprland()
    connectors(**{"eDP-1": "connected", "HDMI-A-1": "connected"})
    time.sleep(0.8)
    yield


def laptop_on(client):
    return {m["name"]: not m["disabled"] for m in client.get("/api/monitors").get_json()["monitors"]}


def wait_until(check, why, seconds=6):
    deadline = time.time() + seconds
    while time.time() < deadline:
        if check():
            return
        time.sleep(0.1)
    pytest.fail(why)


def plug(name, plugged):
    hypr_plug(name, plugged)
    connectors(**{name: "connected" if plugged else "disconnected"})


def test_unplugging_the_only_display_turns_the_laptop_on(client, hypr):
    assert client.post("/api/monitors/project", json={"mode": "only", "name": "external"}).status_code == 200
    assert laptop_on(client) == {"eDP-1": False, "HDMI-A-1": True}
    plug("HDMI-A-1", False)
    wait_until(lambda: laptop_on(client).get("eDP-1") is True, "the laptop screen stayed off with nothing else connected")
    plug("HDMI-A-1", True)   # plugged in again: as it was with both
    wait_until(lambda: laptop_on(client).get("eDP-1") is False, "the arrangement remembered for both screens wasn't put back")
    assert laptop_on(client) == {"eDP-1": False, "HDMI-A-1": True}


def test_nothing_is_done_while_the_set_of_monitors_is_the_same(client, hypr):
    client.post("/api/monitors/project", json={"mode": "only", "name": "external"})
    reloads = tool_calls("hyprctl").count("reload")
    time.sleep(1.2)
    assert tool_calls("hyprctl").count("reload") == reloads
    assert laptop_on(client)["eDP-1"] is False


def test_a_laptop_that_is_on_with_nothing_remembered_is_left_alone(client, hypr):
    plug("HDMI-A-1", False)
    time.sleep(1.2)
    assert tool_calls("hyprctl").count("reload") == 0 and laptop_on(client) == {"eDP-1": True}


def test_starting_the_service_leaves_a_working_setup_alone(client, hypr, start_service):
    """A saved arrangement says the laptop is off; something else switched it on since. A service that has just started doesn't undo that."""
    client.post("/api/monitors/project", json={"mode": "only", "name": "external"})
    state = faketree.hypr_read()
    next(m for m in state["monitors"] if m["name"] == "eDP-1")["disabled"] = False   # changed with another tool since
    faketree.hypr_write(state)
    reloads = tool_calls("hyprctl").count("reload")
    other = start_service({"COOLPILOT_DISPLAY_WATCH_INTERVAL": "0.2", "COOLPILOT_DISPLAY_SETTLE_SECONDS": "0.5"})
    time.sleep(1.2)
    assert tool_calls("hyprctl").count("reload") == reloads
    assert not hypr_monitor("eDP-1")["disabled"] and other.client.get("/api/monitors").get_json()["available"]


def test_starting_the_service_turns_a_dark_setup_on(client, hypr, start_service):
    client.post("/api/monitors/project", json={"mode": "only", "name": "external"})
    plug("HDMI-A-1", False)   # unplugged while nothing was watching: only the laptop screen is left, and it is off
    wait_until(lambda: laptop_on(client).get("eDP-1") is True, "the first service didn't turn it on")
    state = faketree.hypr_read()
    next(m for m in state["monitors"] if m["name"] == "eDP-1")["disabled"] = True
    faketree.hypr_write(state)
    start_service({"COOLPILOT_DISPLAY_WATCH_INTERVAL": "0.2", "COOLPILOT_DISPLAY_SETTLE_SECONDS": "0.5"})
    wait_until(lambda: not hypr_monitor("eDP-1")["disabled"], "a dark screen stayed dark after the start")


def test_a_change_waiting_to_be_kept_is_not_undone_by_a_plug(client, hypr):
    """While the page asks "keep these changes?" the watcher leaves the arrangement alone."""
    client.post("/api/monitors/project", json={"mode": "duplicate", "confirm": True})
    reloads = tool_calls("hyprctl").count("reload")
    plug("HDMI-A-1", False)
    time.sleep(1.2)
    assert tool_calls("hyprctl").count("reload") == reloads
    client.post("/api/monitors/keep")
