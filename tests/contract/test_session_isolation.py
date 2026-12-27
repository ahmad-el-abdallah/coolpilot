"""The service under test must never reach the real desktop or the real home of whoever runs the tests."""
import os

import conftest
import faketree

LEAKS = ("HYPRLAND_INSTANCE_SIGNATURE", "WAYLAND_DISPLAY", "DISPLAY", "SWAYSOCK", "DBUS_SESSION_BUS_ADDRESS", "XDG_RUNTIME_DIR", "XDG_CURRENT_DESKTOP",
         "XAUTHORITY", "SUDO_USER")


def test_the_service_environment_is_made_from_nothing():
    env = conftest.service_environment(1234)
    assert not [k for k in LEAKS if k in env]
    assert env["PATH"] == faketree.BIN and env["COOLPILOT_RUN_USER"] == faketree.RUN_USER
    assert env["COOLPILOT_SESSION_HOME"] == faketree.SESSION_HOME and env["HOME"] == faketree.CONF
    assert os.path.expanduser("~") not in (env["COOLPILOT_SESSION_HOME"], env["HOME"])


def test_a_fake_session_is_the_only_one_and_is_gone_for_the_next_test(client):
    assert client.get("/api/workspaces").get_json()["available"] is False
    faketree.add_session()
    faketree.reset()
    assert [n for n in os.listdir(faketree.RUN_USER) if n.isdigit()] == []
