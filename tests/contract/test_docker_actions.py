"""Docker, doing things to a container: start, stop, restart, pause, kill, remove, the restart policy and the limits, against a fake Engine."""
import threading
import time

from faketree import engine_container as container, engine_read, engine_requests, fake_engine

STOPPED = {"status": "exited"}


def _post(client, path, body=None):
    r = client.post("/api/docker" + path, json=body if body is not None else {})
    return r.status_code, r.get_json()


def _posts():
    """What the Engine was asked to change: [(method, path with the container's id cut to 12, query, body)]."""
    return [(r["method"], r["path"].replace(r["path"].split("/")[2], r["path"].split("/")[2][:12]) if r["path"].count("/") >= 2 else r["path"], r["query"], r["body"])
            for r in engine_requests() if r["method"] != "GET"]


def _one(**kw):
    c = container("web", **kw)
    fake_engine(containers=[c])
    return c


def test_start_stop_restart_pause_unpause_each_look_the_container_up_and_ask_the_engine(client):
    c = _one(status="exited")
    short = c["Id"][:12]
    assert _post(client, "/containers/web/start") == (200, {"ok": True, "action": "start", "container": short})
    assert engine_read()["containers"][0]["State"]["Status"] == "running"
    assert _post(client, "/containers/web/pause") == (200, {"ok": True, "action": "pause", "container": short})
    assert engine_read()["containers"][0]["State"]["Status"] == "paused"
    assert _post(client, "/containers/web/unpause")[1]["action"] == "unpause"
    assert _post(client, "/containers/web/restart")[1]["action"] == "restart"
    assert _post(client, "/containers/web/stop") == (200, {"ok": True, "action": "stop", "container": short})
    assert engine_read()["containers"][0]["State"]["Status"] == "exited"
    assert [(m, p.split("/")[-1], q) for m, p, q, b in _posts()] == [
        ("POST", "start", {}), ("POST", "pause", {}), ("POST", "unpause", {}), ("POST", "restart", {"t": "10"}), ("POST", "stop", {"t": "10"})]
    assert [r["path"] for r in engine_requests() if r["method"] == "GET"] == ["/containers/web/json"] * 5


def test_starting_what_runs_and_stopping_what_does_not_is_fine(client):
    _one()
    assert _post(client, "/containers/web/start")[0] == 200
    _post(client, "/containers/web/stop")
    assert _post(client, "/containers/web/stop")[0] == 200


def test_stop_waits_as_long_as_it_is_told(client):
    _one()
    assert _post(client, "/containers/web/stop", {"timeout": 3})[0] == 200
    assert _post(client, "/containers/web/start")[0] == 200
    assert client.post("/api/docker/containers/web/stop?timeout=30").status_code == 200
    _post(client, "/containers/web/start")
    assert _post(client, "/containers/web/stop", {"timeout": "7"})[0] == 200
    _post(client, "/containers/web/start")
    assert _post(client, "/containers/web/stop", {"timeout": 0})[0] == 200
    assert [q["t"] for m, p, q, b in _posts() if p.endswith("/stop")] == ["3", "30", "7", "0"]


def test_a_stop_time_that_makes_no_sense_is_refused(client):
    _one()
    assert _post(client, "/containers/web/stop", {"timeout": "soon"}) == (400, {"error": "timeout must be a whole number"})
    assert _post(client, "/containers/web/stop", {"timeout": -1}) == (400, {"error": "timeout must be 0-600"})
    assert _post(client, "/containers/web/stop", {"timeout": 601}) == (400, {"error": "timeout must be 0-600"})
    assert _posts() == []


def test_an_unknown_container_is_not_found_for_every_action(client):
    _one()
    for action in ("start", "stop", "restart", "pause", "unpause", "kill", "remove", "restart-policy", "enable", "disable", "update"):
        assert _post(client, f"/containers/zzz/{action}") == (400, {"error": "Container zzz not found"}), action
    assert _posts() == []


def test_what_the_engine_refuses_is_passed_on(client):
    _one(status="exited")
    code, body = _post(client, "/containers/web/pause")
    assert code == 400 and body["error"].startswith("Docker API error: ") and "is not running" in body["error"]
    code, body = _post(client, "/containers/web/kill")
    assert code == 400 and "is not running" in body["error"]


def test_kill_sends_a_signal_and_remove_asks_what_it_is_told(client):
    c = _one()
    assert _post(client, "/containers/web/kill")[1]["action"] == "kill"
    assert _posts()[-1][2] == {"signal": "SIGKILL"}
    _post(client, "/containers/web/start")
    assert _post(client, "/containers/web/kill", {"signal": "SIGTERM"})[0] == 200
    assert _posts()[-1][2] == {"signal": "SIGTERM"}
    _post(client, "/containers/web/start")
    code, body = _post(client, "/containers/web/remove")
    assert code == 400 and "container is running" in body["error"] and body["error"].startswith("Docker API error: ")
    assert _post(client, "/containers/web/remove", {"force": True, "volumes": True}) == (200, {"ok": True, "action": "remove", "container": c["Id"][:12]})
    method, path, query, _ = _posts()[-1]
    assert method == "DELETE" and path == "/containers/" + c["Id"][:12] and query == {"v": "True", "link": "False", "force": "True"}
    assert engine_read()["containers"] == []


def test_remove_a_stopped_container_needs_no_force(client):
    _one(status="exited")
    code, _ = _post(client, "/containers/web/remove")
    assert code == 200 and _posts()[-1][2] == {"v": "False", "link": "False", "force": "False"}


def test_restart_policy_enable_and_disable(client):
    c = _one()
    short = c["Id"][:12]
    assert _post(client, "/containers/web/restart-policy", {"policy": "on-failure"}) == (200, {"ok": True, "container": short, "restart_policy": "on-failure"})
    assert _post(client, "/containers/web/enable") == (200, {"ok": True, "container": short, "restart_policy": "always"})
    assert _post(client, "/containers/web/disable")[1]["restart_policy"] == "no"
    assert _post(client, "/containers/web/restart-policy")[1]["restart_policy"] == "unless-stopped"
    assert [b for m, p, q, b in _posts()] == [{"RestartPolicy": {"Name": n}} for n in ("on-failure", "always", "no", "unless-stopped")]
    assert engine_read()["containers"][0]["HostConfig"]["RestartPolicy"] == {"Name": "unless-stopped"}


def test_a_restart_policy_that_does_not_exist_is_refused_before_the_engine_hears_of_it(client):
    _one()
    code, body = _post(client, "/containers/web/restart-policy", {"policy": "bogus"})
    assert code == 400 and body["error"].startswith("Invalid restart policy: bogus. Must be one of ")
    for name in ("no", "always", "unless-stopped", "on-failure"):
        assert f"'{name}'" in body["error"]
    assert engine_requests() == []


def test_limits_are_sent_in_the_engines_units(client):
    c = _one()
    got = _post(client, "/containers/web/update", {"cpus": 1.5, "memory": "512m", "memory_swap": "1g", "cpuset_cpus": "0,1", "cpu_shares": "512", "blkio_weight": 100})
    assert got == (200, {"ok": True, "container": c["Id"][:12], "updated": ["cpus", "memory", "memory_swap", "cpuset_cpus", "cpu_shares", "blkio_weight"]})
    assert _posts()[-1][3] == {"NanoCpus": 1500000000, "Memory": 536870912, "MemorySwap": 1073741824, "CpusetCpus": "0,1", "CpuShares": 512, "BlkioWeight": 100}


def test_memory_can_be_written_the_way_docker_reads_it(client):
    _one()
    for text, value in (("100", 100), ("1.5k", 1536), ("2G", 2 * 1024 ** 3), ("64mb", 64 * 1024 ** 2), ("10KB", 10240), ("300b", 300), (2048, 2048)):
        assert _post(client, "/containers/web/update", {"memory": text})[0] == 200, text
        assert _posts()[-1][3] == {"Memory": value}, text


def test_memory_that_is_not_a_size_is_refused(client):
    _one()
    code, body = _post(client, "/containers/web/update", {"memory": "5x"})
    assert code == 400 and body["error"] == ("Docker API error: The specified value for memory (5x) should specify the units. "
                                              "The postfix should be one of the `b` `k` `m` `g` characters")
    code, body = _post(client, "/containers/web/update", {"memory": "abcm"})
    assert code == 400 and body["error"] == "Docker API error: Failed converting the string value for memory (abc) to an integer."
    assert _posts() == []


def test_zero_and_empty_mean_leave_it_as_it_is(client):
    c = _one()
    assert _post(client, "/containers/web/update", {"cpus": 0, "memory": "", "cpu_shares": 0, "cpuset_cpus": "", "blkio_weight": "0"}) == \
        (200, {"ok": True, "container": c["Id"][:12], "updated": []})
    assert _posts() == []                                       # nothing to change: the Engine is not asked
    assert _post(client, "/containers/web/update") == (200, {"ok": True, "container": c["Id"][:12], "updated": []})
    assert _posts() == []


def test_a_restart_policy_with_a_retry_limit_through_update(client):
    _one()
    assert _post(client, "/containers/web/update", {"restart_policy": "on-failure", "restart_max_retry": 3})[1]["updated"] == ["restart_policy"]
    assert _posts()[-1][3] == {"RestartPolicy": {"Name": "on-failure", "MaximumRetryCount": 3}}
    _post(client, "/containers/web/update", {"restart_policy": "always", "restart_max_retry": 3})
    assert _posts()[-1][3] == {"RestartPolicy": {"Name": "always"}}
    _post(client, "/containers/web/update", {"restart_policy": "on-failure", "restart_max_retry": 0})
    assert _posts()[-1][3] == {"RestartPolicy": {"Name": "on-failure"}}
    _post(client, "/containers/web/update", {"restart_policy": "on-failure", "restart_max_retry": None})
    assert _posts()[-1][3] == {"RestartPolicy": {"Name": "on-failure"}}


def test_what_can_only_be_chosen_when_a_container_is_made_is_refused(client):
    _one()
    assert _post(client, "/containers/web/update", {"oom_score_adj": 5}) == (400, {"error": "oom_score_adj can only be chosen when a container is created"})
    assert _post(client, "/containers/web/update", {"cpus": 1, "oom_kill_disable": True}) == (400, {"error": "oom_kill_disable can only be chosen when a container is created"})
    assert engine_requests() == []


def test_limits_that_are_not_numbers_are_refused(client):
    _one()
    for body in ({"cpus": "many"}, {"cpu_shares": "x"}, {"blkio_weight": "q"}):
        code, answer = _post(client, "/containers/web/update", body)
        assert code == 400 and answer["error"].startswith("Docker API error: "), body
    assert _posts() == []


def test_the_body_of_a_change_must_be_an_object(client):
    _one()
    r = client.post("/api/docker/containers/web/update", json=[1])
    assert r.status_code == 400 and r.get_json() == {"error": "the request must be a JSON object"}


def test_a_container_that_takes_long_to_stop_does_not_stop_the_service_answering(client):
    c = _one()
    fake_engine(containers=[c], stall={f"/containers/{c['Id']}/stop": 3})
    answer = {}
    t = threading.Thread(target=lambda: answer.update(r=_post(client, "/containers/web/stop", {"timeout": 30})))
    t.start()
    time.sleep(0.4)
    slowest = 0
    for _ in range(8):
        started = time.time()
        assert client.get("/api/sensors").status_code == 200
        slowest = max(slowest, time.time() - started)
        time.sleep(0.05)
    assert t.is_alive() and slowest < 1.0
    t.join(15)
    assert answer["r"][0] == 200
