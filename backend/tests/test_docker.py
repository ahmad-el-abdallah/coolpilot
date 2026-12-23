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


# ------------------------------------------------------------------ through the SDK
class FakeDocker:
    """The parts of docker.DockerClient used here, as strict about arguments as the real one."""
    def __init__(self):
        self.calls = []
        self.short_id, self.id, self.containers = "abc", "abc123", self
        self.client = self.api = self

    def get(self, _id):
        return self

    def logs(self, stdout=True, stderr=True, stream=False, timestamps=False, tail="all", since=None,
             follow=None, until=None):
        for t in (since, until):
            assert t is None or (isinstance(t, (int, float)) and t > 0)
        self.calls.append(("logs", tail, since, until))
        return b"2030-01-01 hello\n"

    def stop(self, timeout):
        self.calls.append(("stop", timeout))

    def exec_create(self, container, cmd, stdout=True, stderr=True, stdin=False, tty=False, privileged=False,
                    user="", environment=None, workdir=None, detach_keys=None):
        self.calls.append(("exec", cmd, tty))
        return {"Id": "e1"}

    def exec_start(self, exec_id, detach=False, tty=False):
        return b"" if detach else b"hi\n"

    def exec_inspect(self, exec_id):
        return {"ExitCode": 3}

    def _url(self, path, *args):
        return path.format(*args)

    def _post_json(self, url, data):
        self.calls.append((url, data))

    def _result(self, res, json=False):
        return {}


@pytest.fixture
def sdk(monkeypatch):
    fake = FakeDocker()

    class Utils:
        @staticmethod
        def parse_bytes(v):
            return {"512m": 512 * 1024 ** 2}[v]

    class Module:
        utils = Utils
    monkeypatch.setattr(connection, "DOCKER_SDK_AVAILABLE", True)
    monkeypatch.setattr(connection, "get_client", lambda: fake)
    monkeypatch.setattr(connection, "load_sdk", lambda: Module)
    return fake


def test_logs(client, sdk):
    r = client.get("/api/docker/containers/abc/logs?tail=5")
    assert r.status_code == 200 and "hello" in r.get_json()["logs"]
    client.get("/api/docker/containers/abc/logs?since=1700000000&until=2030-12-31T18:00:00Z")
    assert sdk.calls == [("logs", 5, None, None), ("logs", 100, 1700000000.0, 1924970400.0)]
    assert client.get("/api/docker/containers/abc/logs?since=yesterday").status_code == 400
    assert client.get("/api/docker/containers/abc/logs?tail=lots").status_code == 400


def test_exec(client, sdk):
    r = client.post("/api/docker/containers/abc/exec", json={"cmd": ["sh", "-c", "ls"], "tty": True}).get_json()
    assert r == {"output": "hi\n", "exit_code": 3, "detach": False}
    r = client.post("/api/docker/containers/abc/exec", json={"cmd": ["ls"], "detach": True}).get_json()
    assert r["ok"] is True and r["exec_id"] == "e1"


def test_limits(client, sdk):
    url = "/api/docker/containers/abc/update"
    # what the Limits tab sends: text, with 0 for what isn't set
    r = client.post(url, json={"cpus": "1.5", "memory": "512m", "cpu_shares": "0", "blkio_weight": "0"})
    assert r.get_json()["updated"] == ["cpus", "memory"]
    client.post(url, json={"restart_policy": "on-failure", "restart_max_retry": 3})
    assert sdk.calls == [
        ("/containers/abc123/update", {"NanoCpus": 1_500_000_000, "Memory": 512 * 1024 ** 2}),
        ("/containers/abc123/update", {"RestartPolicy": {"Name": "on-failure", "MaximumRetryCount": 3}})]
    r = client.post(url, json={"oom_score_adj": 5})
    assert r.status_code == 400 and "created" in r.get_json()["error"]
    assert client.post(url, json={"cpus": "many"}).status_code == 400
    assert client.post(url, json={"container_id": "x"}).status_code == 200


def test_stop_timeout(client, sdk):
    url = "/api/docker/containers/abc/stop"
    client.post(url)
    client.post(url, json={"timeout": "3"})
    client.post(url + "?timeout=4")
    assert sdk.calls == [("stop", 10), ("stop", 3), ("stop", 4)]
    for bad in ("soon", None, -1, 9999):
        assert client.post(url, json={"timeout": bad}).status_code == 400


# ------------------------------------------------------------------ through the `docker` command
def test_cli_commands(client, monkeypatch):
    calls = []
    monkeypatch.setattr(connection, "DOCKER_SDK_AVAILABLE", False)
    monkeypatch.setattr(connection, "run_docker_cli", lambda args, timeout=30: calls.append((args, timeout)) or Result())
    client.post("/api/docker/containers/abc/remove", json={"force": True})
    client.post("/api/docker/containers/abc/stop", json={"timeout": 60})
    client.post("/api/docker/containers/abc/update", json={
        "cpus": "1.5", "cpu_shares": "0", "restart_policy": "on-failure", "restart_max_retry": 3})
    assert calls == [(["rm", "-f", "abc"], 30), (["stop", "-t=60", "abc"], 90),
                     (["update", "--cpus=1.5", "--restart=on-failure:3", "abc"], 30)]


def test_cli_logs_include_error_output_in_order(client, monkeypatch):
    monkeypatch.setattr(connection, "DOCKER_SDK_AVAILABLE", False)
    monkeypatch.setattr(connection, "run_docker_cli", lambda args: Result("T1 a\nT3 c\n", err="T2 b\n"))
    assert client.get("/api/docker/containers/abc/logs").get_json()["logs"] == "T1 a\nT2 b\nT3 c\n"


def test_available_without_docker(client, monkeypatch):
    monkeypatch.setattr(connection, "DOCKER_SDK_AVAILABLE", False)   # and PATH has no `docker`
    r = client.get("/api/docker/available")
    assert r.status_code == 200 and r.get_json() == {"available": False}
