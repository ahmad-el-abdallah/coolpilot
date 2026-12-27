"""Docker, reading: containers, one container's details, images, networks, volumes, disk use and live stats, against a fake Engine (fakeengine.py)."""
import time

from faketree import (engine_container as container, engine_image as image, engine_network as network, engine_requests, engine_volume as volume,
                      fake_engine)

COMPOSE = {"com.docker.compose.project": "shop", "com.docker.compose.service": "web", "com.docker.compose.project.working_dir": "/srv/shop",
           "com.docker.compose.oneoff": "False"}


def _get(client, path):
    r = client.get("/api/docker" + path)
    return r.status_code, r.get_json()


def test_available_when_the_engine_answers_and_not_when_it_does_not(client):
    assert _get(client, "/available") == (200, {"available": False})
    fake_engine()
    assert _get(client, "/available") == (200, {"available": True})


def test_containers_with_everything_the_page_shows(client):
    web = container("shop-web-1", "nginx:1.27", labels=COMPOSE, restart="unless-stopped",
                    ports={"80/tcp": [{"HostIp": "0.0.0.0", "HostPort": "8080"}, {"HostIp": "127.0.0.1", "HostPort": "8443"}], "9000/tcp": None, "53/udp": []})   # the Engine sorts them
    old = container("old", "busybox", status="exited", created="2026-11-01T01:02:03.999Z")
    fake_engine(containers=[web, old])
    code, rows = _get(client, "/containers")
    assert code == 200 and len(rows) == 2
    r = next(x for x in rows if x["name"] == "shop-web-1")
    assert r == {"id": web["Id"][:12], "name": "shop-web-1", "image": "nginx:1.27", "status": "running", "state": "running",
                 "ports": ["53/udp (not published)", "8080->80/tcp", "127.0.0.1:8443->80/tcp", "9000/tcp (not published)"],
                 "created": "2026-12-20 10:11:12", "restart_policy": "unless-stopped", "labels": COMPOSE,
                 "project": "shop", "service": "web", "working_dir": "/srv/shop", "oneoff": False}
    o = next(x for x in rows if x["name"] == "old")
    assert o["status"] == "exited" and o["project"] == "" and o["labels"] == {} and o["oneoff"] is False and o["created"] == "2026-11-01 01:02:03"
    assert any(q["path"] == "/containers/json" and q["query"].get("all") in ("1", "true") for q in engine_requests())


def test_only_running_containers_when_asked(client):
    fake_engine(containers=[container("up"), container("down", status="exited")])
    code, rows = _get(client, "/containers?all=false")
    assert [r["name"] for r in rows] == ["up"]
    assert [r["name"] for r in _get(client, "/containers?all=TRUE")[1]] == ["up", "down"]
    assert [r["name"] for r in _get(client, "/containers?all=yes")[1]] == ["up"]       # anything but "true" means false


def test_a_oneoff_compose_container(client):
    fake_engine(containers=[container("run", labels={**COMPOSE, "com.docker.compose.oneoff": "True"})])
    assert _get(client, "/containers")[1][0]["oneoff"] is True


def test_no_containers_and_no_engine(client):
    fake_engine()
    assert _get(client, "/containers") == (200, [])
    from faketree import stop_engine
    stop_engine()
    code, body = _get(client, "/containers")
    assert code == 400 and body["error"].startswith("Failed to list containers: ")


def test_inspect_is_the_engines_answer_as_it_is(client):
    c = container("web", "nginx")
    fake_engine(containers=[c])
    code, body = _get(client, "/containers/web")
    assert code == 200 and body == c
    assert _get(client, "/containers/" + c["Id"][:12])[1] == c
    assert _get(client, "/containers/nothere") == (400, {"error": "Container nothere not found"})


def test_the_details_drawer(client):
    c = container("web", "nginx:1.27", labels={"a": "b"}, ports={"80/tcp": [{"HostIp": "", "HostPort": "80"}]}, restart="on-failure",
                  mounts=[{"Type": "bind", "Source": "/srv", "Destination": "/data", "Mode": "ro", "RW": False, "Propagation": "rprivate"},
                          {"Type": "volume", "Name": "v", "Source": "/var/lib/docker/volumes/v/_data", "Destination": "/v", "Driver": "local", "Mode": "z", "RW": True}],
                  env=["A=1", "B=2"], NanoCpus=1500000000, Memory=268435456, MemorySwap=536870912, CpusetCpus="0-1", CpuShares=512, BlkioWeight=300,
                  OomScoreAdj=-100, OomKillDisable=True)
    c["State"]["Health"] = {"Status": "healthy", "Log": [{"n": i} for i in range(8)]}
    c["Config"]["User"] = "www"
    fake_engine(containers=[c])
    code, d = _get(client, "/containers/web/details")
    assert code == 200
    assert d == {
        "id": c["Id"][:12], "name": "web", "status": "running", "image": "nginx:1.27", "state": "running", "created": "2026-12-20 10:11:12",
        "started_at": "2026-12-21 08:00:01", "finished_at": "0001-01-01 00:00:00", "exit_code": 0, "restart_policy": "on-failure", "restart_count": 0,
        "ports": ["80->80/tcp"], "labels": {"a": "b"}, "env": ["A=1", "B=2"], "cmd": ["nginx", "-g", "daemon off;"], "entrypoint": ["/docker-entrypoint.sh"],
        "working_dir": "/", "user": "www",
        "networks": {"bridge": {"ip": "172.17.0.2", "gateway": "172.17.0.1", "mac": "02:42:ac:11:00:02"}},
        "mounts": [{"type": "bind", "source": "/srv", "destination": "/data", "mode": "ro", "rw": False, "propagation": "rprivate"},
                   {"type": "volume", "source": "/var/lib/docker/volumes/v/_data", "destination": "/v", "mode": "z", "rw": True, "propagation": ""}],
        "health": {"status": "healthy", "log": [{"n": i} for i in range(3, 8)]},
        "resources": {"cpus": 1.5, "memory_limit": 268435456, "memory_swap_limit": 536870912, "cpuset_cpus": "0-1", "cpu_shares": 512, "blkio_weight": 300,
                      "oom_score_adj": -100, "oom_kill_disable": True},
        "hostname": c["Config"]["Hostname"], "domainname": ""}
    assert _get(client, "/containers/zzz/details") == (400, {"error": "Container zzz not found"})


def test_the_details_of_a_plain_container_have_no_cpu_limit_and_no_health(client):
    fake_engine(containers=[container("plain", status="exited")])
    d = _get(client, "/containers/plain/details")[1]
    assert d["resources"]["cpus"] is None and d["health"] == {"status": "none", "log": []} and d["exit_code"] == 137
    assert d["finished_at"] == "2026-12-22 09:30:00" and d["mounts"] == []


def test_images_one_row_per_tag(client):
    a = image(["nginx:latest", "nginx:1.27"], size=1572864 * 10, created="2026-12-01T10:20:30.5Z")
    b = image(["busybox:1"], size=1234567)
    gone = image([], seed="dangling")
    fake_engine(images=[a, b, gone])
    code, rows = _get(client, "/images")
    assert code == 200
    assert rows == [{"id": a["Id"][:19], "repo_tags": ["nginx:latest"], "size_mb": 15.0, "created": "2026-12-01 10:20:30"},
                    {"id": a["Id"][:19], "repo_tags": ["nginx:1.27"], "size_mb": 15.0, "created": "2026-12-01 10:20:30"},
                    {"id": b["Id"][:19], "repo_tags": ["busybox:1"], "size_mb": 1.2, "created": "2026-12-01 00:00:00"}]


def test_networks_and_the_containers_on_them(client):
    n = network("appnet", "overlay", "swarm", containers=["abc", "def"])
    fake_engine(networks=[network("bridge"), n])
    code, rows = _get(client, "/networks")
    assert code == 200
    assert rows[1] == {"id": n["Id"][:12], "name": "appnet", "driver": "overlay", "scope": "swarm", "containers": ["abc", "def"]}
    assert rows[0]["containers"] == []


def test_volumes_with_their_size_when_the_engine_knows_it(client):
    fake_engine(volumes=[volume("data", size=5 * 1024 * 1024 + 300000), volume("plain"), volume("nfs", driver="nfs", size=-1)])
    code, rows = _get(client, "/volumes")
    assert code == 200
    assert rows == [{"name": "data", "driver": "local", "mountpoint": "/var/lib/docker/volumes/data/_data", "size_mb": 5.3},
                    {"name": "plain", "driver": "local", "mountpoint": "/var/lib/docker/volumes/plain/_data", "size_mb": 0.0},
                    {"name": "nfs", "driver": "nfs", "mountpoint": "/var/lib/docker/volumes/nfs/_data", "size_mb": -0.0}]


def test_disk_use(client):
    fake_engine(df={"LayersSize": 1000, "Images": [{"Size": 1}, {"Size": 2}], "Containers": [{"SizeRw": 10}, {"SizeRw": None}, {}],
                    "Volumes": [{"UsageData": {"Size": 7}}, {"UsageData": None}, {}], "BuildCache": [{"Size": 5}, {"Size": None}]})
    assert _get(client, "/system/df") == (200, {"images_size": 1000, "containers_size": 10, "volumes_size": 7, "build_cache_size": 5,
                                                "images": 2, "containers": 3, "volumes": 3, "build_cache": 2})
    fake_engine(df={"LayersSize": 0, "Images": [{"Size": 4}, {"Size": 6}], "Containers": None, "Volumes": None, "BuildCache": None})
    assert _get(client, "/system/df")[1] == {"images_size": 10, "containers_size": 0, "volumes_size": 0, "build_cache_size": 0,
                                             "images": 2, "containers": 0, "volumes": 0, "build_cache": 0}


def _stats(cpu_total, cpu_pre, sys_total, sys_pre, online=4, usage=300 * 2 ** 20, cache=100 * 2 ** 20, limit=1024 * 2 ** 20):
    return {"cpu_stats": {"cpu_usage": {"total_usage": cpu_total}, "system_cpu_usage": sys_total, "online_cpus": online},
            "precpu_stats": {"cpu_usage": {"total_usage": cpu_pre}, "system_cpu_usage": sys_pre},
            "memory_stats": {"usage": usage, "limit": limit, "stats": {"inactive_file": cache}},
            "networks": {"eth0": {"rx_bytes": 3 * 2 ** 20, "tx_bytes": 2 ** 20}, "eth1": {"rx_bytes": 2 ** 20, "tx_bytes": 0}},
            "blkio_stats": {"io_service_bytes_recursive": [{"op": "Read", "value": 2 * 2 ** 20}, {"op": "Write", "value": 5 * 2 ** 20}, {"op": "Read", "value": 2 ** 20}, {"op": "Sync", "value": 9}]},
            "pids_stats": {"current": 12}}


def test_live_stats_are_worked_out_like_docker_stats_and_kept_for_two_seconds(client):
    time.sleep(2.1)                                            # the service keeps the last answer for 2 s, even from an earlier test
    a, b, off = container("a"), container("b"), container("off", status="exited")
    fake_engine(containers=[a, b, off], stats={a["Id"]: _stats(2000, 1000, 10000, 8000), b["Id"]: {"cpu_stats": {}, "memory_stats": {}}})
    code, rows = _get(client, "/stats")
    assert code == 200
    row = {r["name"]: r for r in rows}
    assert set(row) == {"a", "b"}
    ra = row["a"]
    assert (ra["id"], ra["cpu_percent"], ra["memory_usage_mb"], ra["memory_limit_mb"], ra["memory_percent"]) == (a["Id"][:12], 200.0, 200.0, 1024.0, 19.5)
    assert (ra["network_rx_mb"], ra["network_tx_mb"], ra["block_read_mb"], ra["block_write_mb"], ra["pids"]) == (4.0, 1.0, 3.0, 5.0, 12)
    assert abs(ra["timestamp"] - time.time()) < 30
    rb = row["b"]
    assert (rb["cpu_percent"], rb["memory_usage_mb"], rb["memory_limit_mb"], rb["memory_percent"], rb["pids"]) == (0.0, 0.0, 0.0, 0.0, 0)
    before = len([r for r in engine_requests() if r["path"].endswith("/stats")])
    assert before == 2
    assert _get(client, "/stats")[1] == rows                  # a second ask at once is answered from memory
    assert len([r for r in engine_requests() if r["path"].endswith("/stats")]) == before
    time.sleep(2.1)
    _get(client, "/stats")
    assert len([r for r in engine_requests() if r["path"].endswith("/stats")]) == before * 2


def test_a_container_whose_stats_fail_is_left_out(client):
    time.sleep(2.1)
    a, b = container("a"), container("b")
    fake_engine(containers=[a, b], stats={a["Id"]: _stats(2000, 1000, 10000, 8000)})   # no stats for b: the Engine answers 500
    assert [r["name"] for r in _get(client, "/stats")[1]] == ["a"]


def test_stats_with_no_block_io_list_and_no_networks_still_count(client):
    time.sleep(2.1)
    a = container("a")
    st = _stats(2000, 1000, 10000, 8000)
    st["blkio_stats"] = {"io_service_bytes_recursive": None}
    st["networks"] = None
    fake_engine(containers=[a], stats={a["Id"]: st})
    (r,) = _get(client, "/stats")[1]
    assert (r["block_read_mb"], r["block_write_mb"], r["network_rx_mb"], r["network_tx_mb"], r["cpu_percent"]) == (0.0, 0.0, 0.0, 0.0, 200.0)


def test_a_slow_engine_does_not_stop_the_service_answering_other_calls(client):
    import threading
    fake_engine(containers=[container("slow")], stall={"/containers/json": 3})
    answer = {}
    t = threading.Thread(target=lambda: answer.update(r=_get(client, "/containers")))
    t.start()
    time.sleep(0.3)
    slowest = 0
    for _ in range(8):
        started = time.time()
        assert client.get("/api/sensors").status_code == 200
        slowest = max(slowest, time.time() - started)
        time.sleep(0.05)
    assert t.is_alive()                                        # still waiting for the Engine
    assert slowest < 1.0
    t.join(15)
    assert answer["r"][0] == 200 and answer["r"][1][0]["name"] == "slow"
