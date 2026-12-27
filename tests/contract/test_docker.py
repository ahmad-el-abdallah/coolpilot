"""The Docker daemon switch (systemctl) and "Docker isn't installed".

What Docker itself answers (containers, logs, exec, limits...) is in the other test_docker_*.py files, with a fake Docker Engine on a socket."""
import os

from faketree import BIN, LOGS, tool_calls


def _systemctl(active="inactive", enabled="disabled"):
    """A systemctl that answers is-active / is-enabled and logs every call."""
    path = os.path.join(BIN, "systemctl")
    with open(path, "w") as f:
        f.write(f'#!/bin/sh\necho "$*" >> "{LOGS}/systemctl.log"\n'
                f'case "$1" in is-active) echo {active};; is-enabled) echo {enabled};; esac\nexit 0\n')
    os.chmod(path, 0o755)


def test_status_reports_running_and_enabled(client):
    _systemctl("active", "enabled")
    d = client.get("/api/docker/daemon/status").get_json()
    assert d["running"] is True and d["enabled"] is True
    _systemctl("inactive", "disabled")
    d = client.get("/api/docker/daemon/status").get_json()
    assert d["running"] is False and d["enabled"] is False


def test_enable_disable_touch_socket_too(client):
    _systemctl()
    assert client.post("/api/docker/daemon/enable").status_code == 200
    calls = tool_calls("systemctl")
    assert "enable docker" in calls and "enable docker.socket" in calls
    assert client.post("/api/docker/daemon/disable").status_code == 200
    calls = tool_calls("systemctl")
    assert "disable docker" in calls and "disable docker.socket" in calls


def test_start_stop_do_not_change_boot_state(client):
    _systemctl()
    client.post("/api/docker/daemon/start")
    client.post("/api/docker/daemon/stop")
    calls = tool_calls("systemctl")
    assert any(c.startswith("start") for c in calls) and any(c.startswith("stop") for c in calls)
    assert not any(c.startswith(("enable", "disable")) for c in calls)


def test_unknown_action_404(client):
    assert client.post("/api/docker/daemon/explode").status_code == 404


def test_available_without_docker(client):
    r = client.get("/api/docker/available")
    assert r.status_code == 200 and r.get_json() == {"available": False}


def test_a_fake_tool_answers_and_logs(client):
    from faketree import fake_tool
    fake_tool("systemctl", "active")                      # the same answer to every question
    assert client.get("/api/docker/daemon/status").get_json()["running"] is True
    assert tool_calls("systemctl")[0].startswith("is-")
