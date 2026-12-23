"""Docker daemon enable/disable/start/stop + stats parsing (no real Docker needed)."""
import subprocess

import pytest

from coolpilot.docker_engine import connection, containers, daemon, stats


class Result:
    def __init__(self, out="", rc=0, err=""):
        self.stdout, self.returncode, self.stderr = out, rc, err


@pytest.fixture
def api(client, monkeypatch):
    calls = []
    state = {"active": "inactive", "enabled": "disabled"}

    def fake_run(cmd, **kw):
        calls.append(cmd)
        if cmd[:2] == ["systemctl", "is-active"]:
            return Result(state["active"])
        if cmd[:2] == ["systemctl", "is-enabled"]:
            return Result(state["enabled"])
        return Result()

    monkeypatch.setattr(subprocess, "run", fake_run)
    monkeypatch.setattr(daemon.shutil, "which", lambda n: "/bin/" + n if n == "systemctl" else None)
    c = client
    return c, calls, state


def test_status_reports_running_and_enabled(api):
    c, _, state = api
    state.update(active="active", enabled="enabled")
    d = c.get("/api/docker/daemon/status").get_json()
    assert d["running"] is True and d["enabled"] is True


def test_enable_disable_touch_socket_too(api):
    c, calls, _ = api
    assert c.post("/api/docker/daemon/enable").status_code == 200
    assert ["systemctl", "enable", "docker"] in calls and ["systemctl", "enable", "docker.socket"] in calls
    assert c.post("/api/docker/daemon/disable").status_code == 200
    assert ["systemctl", "disable", "docker"] in calls and ["systemctl", "disable", "docker.socket"] in calls


def test_start_stop_do_not_change_boot_state(api):
    c, calls, _ = api
    c.post("/api/docker/daemon/start")
    c.post("/api/docker/daemon/stop")
    assert not any(cmd[1] in ("enable", "disable") for cmd in calls if len(cmd) > 1)


def test_unknown_action_404(api):
    c, _, _ = api
    assert c.post("/api/docker/daemon/explode").status_code == 404


def test_stats_cgroup_v2_uses_online_cpus():
    raw = {
        "cpu_stats": {"cpu_usage": {"total_usage": 300}, "system_cpu_usage": 2000, "online_cpus": 4},
        "precpu_stats": {"cpu_usage": {"total_usage": 100}, "system_cpu_usage": 1000},
        "memory_stats": {"usage": 300 * 1024 * 1024, "limit": 1024 * 1024 * 1024, "stats": {"inactive_file": 100 * 1024 * 1024}},
    }
    s = stats._parse_stats_sdk("abc", "web", raw)
    assert s.cpu_percent == 80.0  # 200/1000 * 4 cpus * 100
    assert s.memory_usage_mb == 200.0


def test_compose_meta_from_labels():
    m = containers._compose_meta({
        "com.docker.compose.project": "sentryx", "com.docker.compose.service": "celery-worker",
        "com.docker.compose.project.working_dir": "/srv/SentryX", "com.docker.compose.oneoff": "True",
    })
    assert m == {"project": "sentryx", "service": "celery-worker", "working_dir": "/srv/SentryX", "oneoff": True}
    assert containers._compose_meta(None) == {"project": "", "service": "", "working_dir": "", "oneoff": False}


def test_cli_listing_groups_by_compose_label(monkeypatch):
    monkeypatch.setattr(connection, "DOCKER_SDK_AVAILABLE", False)
    rows = [
        "abc123def456\tsentryx-redis-1\tredis\tUp 2 hours\trunning\t6379/tcp\t2026-12-06\tsentryx\tredis\t/srv/SentryX\t",
        "fff000fff000\tlonely\tnginx\tExited (0)\texited\t\t2026-12-06\t\t\t\t",  # standalone, trailing tabs
    ]
    monkeypatch.setattr(connection, "run_docker_cli", lambda args: Result("\n".join(rows)))
    a, b = containers.list_containers()
    assert (a.project, a.service, a.status, a.oneoff) == ("sentryx", "redis", "running", False)
    assert (b.project, b.service) == ("", "")
