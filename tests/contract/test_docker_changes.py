"""Docker, pulling and pruning images, creating and removing networks and volumes, connecting containers, the big clean-up."""
import json
import threading
import time

from faketree import (engine_container as container, engine_image as image, engine_network as network, engine_read, engine_requests, engine_volume as volume,
                      fake_engine)


def _post(client, path, body=None):
    r = client.post("/api/docker" + path, json=body if body is not None else {})
    return r.status_code, r.get_json()


def _calls(skip_gets=False):
    return [(r["method"], r["path"], r["query"], r["body"]) for r in engine_requests() if not (skip_gets and r["method"] == "GET")]


def _paths(*, gets=True):
    return [(m, p) for m, p, q, b in _calls(not gets)]


# ------------------------------------------------------------------ pulling

def test_pull_asks_for_the_tag_and_then_looks_the_image_up(client):
    fake_engine(registry={"nginx:1.27": image(["nginx:1.27"], seed="n127")})
    assert _post(client, "/images/pull", {"image": "nginx:1.27"}) == (200, {"ok": True, "image": "nginx:1.27"})
    assert _calls() == [("POST", "/images/create", {"fromImage": "nginx", "tag": "1.27"}, None), ("GET", "/images/nginx:1.27/json", {}, None)]
    assert [i["RepoTags"] for i in engine_read()["images"]] == [["nginx:1.27"]]
    assert client.get("/api/docker/images").get_json()[0]["repo_tags"] == ["nginx:1.27"]


def test_a_name_with_no_tag_is_latest_and_a_registry_with_a_port_is_not_a_tag(client):
    fake_engine(registry={"busybox:latest": image(["busybox:latest"], seed="b"), "localhost:5000/app:2": image(["x"], seed="app"),
                          "localhost:5000/tool:latest": image(["y"], seed="tool")})
    assert _post(client, "/images/pull", {"image": "busybox"})[0] == 200
    assert _post(client, "/images/pull", {"image": "localhost:5000/app:2"})[0] == 200
    assert _post(client, "/images/pull", {"image": "localhost:5000/tool"})[0] == 200
    creates = [q for m, p, q, b in _calls() if p == "/images/create"]
    assert creates == [{"fromImage": "busybox", "tag": "latest"}, {"fromImage": "localhost:5000/app", "tag": "2"}, {"fromImage": "localhost:5000/tool", "tag": "latest"}]


def test_a_digest_is_pulled_by_its_digest(client):
    fake_engine(registry={"app@sha256:abc123": image(["app@sha256:abc123"], seed="dig")})
    assert _post(client, "/images/pull", {"image": "app@sha256:abc123"})[0] == 200
    assert _calls()[0][2] == {"fromImage": "app", "tag": "sha256:abc123"} and _calls()[1][1] == "/images/app@sha256:abc123/json"


def test_a_pull_needs_an_image_and_says_what_went_wrong(client):
    fake_engine(registry={"bad:latest": {"stream_error": "boom"}})
    assert _post(client, "/images/pull", {}) == (400, {"error": "image is required"})
    assert _post(client, "/images/pull", {"image": ""}) == (400, {"error": "image is required"})
    assert engine_requests() == []
    code, body = _post(client, "/images/pull", {"image": "nope:1"})
    assert code == 400 and body["error"].startswith("Docker pull failed: ") and "pull access denied for nope" in body["error"]
    code, body = _post(client, "/images/pull", {"image": "bad:latest"})        # the Engine said 200 and then an error in its progress: the image is not there
    assert code == 400 and body["error"].startswith("Docker pull failed: ")
    assert _post(client, "/images/pull", {"image": 5})[1]["error"].startswith("Docker pull failed: ")      # a number is taken as text


def test_a_slow_pull_does_not_stop_the_service_answering(client):
    fake_engine(registry={"big:latest": image(["big:latest"], seed="big")}, stall={"/images/create": 3})
    answer = {}
    t = threading.Thread(target=lambda: answer.update(r=_post(client, "/images/pull", {"image": "big"})))
    t.start()
    time.sleep(0.4)
    slowest = 0
    for _ in range(8):
        started = time.time()
        assert client.get("/api/sensors").status_code == 200
        slowest = max(slowest, time.time() - started)
        time.sleep(0.05)
    assert t.is_alive() and slowest < 1.0
    t.join(20)
    assert answer["r"] == (200, {"ok": True, "image": "big"})


# ------------------------------------------------------------------ removing and pruning images

def test_remove_an_image_by_tag_or_id(client):
    a, b = image(["nginx:latest", "nginx:1.27"], seed="a"), image(["busybox:1"], seed="b")
    fake_engine(images=[a, b])
    assert _post(client, "/images/nginx:latest/remove") == (200, {"ok": True, "image": "nginx:latest"})
    assert _calls() == [("DELETE", "/images/nginx:latest", {"force": "False", "noprune": "False"}, None)]
    assert engine_read()["images"][0]["RepoTags"] == ["nginx:1.27"]                  # one name less, the image stays
    assert _post(client, "/images/" + b["Id"] + "/remove", {"force": True})[0] == 200
    assert [i["Id"] for i in engine_read()["images"]] == [a["Id"]]
    assert _calls()[-1][2] == {"force": "True", "noprune": "False"}


def test_an_image_in_use_stays_unless_forced_and_one_that_is_not_there_is_not_found(client):
    a = image(["nginx:latest"], seed="a")
    fake_engine(images=[a], containers=[container("web", "nginx:latest")])
    code, body = _post(client, "/images/nginx:latest/remove")
    assert code == 400 and body["error"].startswith("Docker API error: ") and "image is being used" in body["error"]
    assert _post(client, "/images/zzz/remove") == (400, {"error": "Image zzz not found"})
    assert _post(client, "/images/nginx:latest/remove", {"force": True})[0] == 200


def test_prune_images_sends_the_filters_the_way_docker_writes_them(client):
    dangling = image([], seed="dangling", size=1000)
    fake_engine(images=[image(["nginx:latest"], seed="a"), dangling])
    code, body = _post(client, "/images/prune")
    assert (code, body["ok"], body["space_reclaimed"], [d["Deleted"] for d in body["deleted"]]) == (200, True, 1000, [dangling["Id"]])
    assert _calls() == [("POST", "/images/prune", {"filters": "{}"}, None)]
    assert _post(client, "/images/prune") == (200, {"ok": True, "deleted": None, "space_reclaimed": 0})            # nothing to remove: the Engine says null
    _post(client, "/images/prune", {"filters": {"dangling": False, "until": "24h", "label": ["a", "b"], "n": 3, "yes": True}})
    assert json.loads(_calls()[-1][2]["filters"]) == {"dangling": ["false"], "until": ["24h"], "label": ["a", "b"], "n": ["3"], "yes": ["true"]}
    assert _post(client, "/images/prune", {"filters": 5}) == (400, {"error": "filters must be a JSON object"})
    assert _post(client, "/images/prune", {"filters": None})[0] == 200


# ------------------------------------------------------------------ networks

def test_create_a_network(client):
    fake_engine(networks=[network("bridge")])
    code, body = _post(client, "/networks", {"name": "net1", "driver": "macvlan", "options": {"parent": "eth0"}})
    made = engine_read()["networks"][-1]
    assert (code, body) == (200, {"ok": True, "id": made["Id"][:12], "name": "net1"})
    assert _calls()[0] == ("POST", "/networks/create", {}, {"Name": "net1", "Driver": "macvlan", "Options": {"parent": "eth0"}})
    assert _calls()[1][:2] == ("GET", "/networks/" + made["Id"])
    assert _post(client, "/networks", {"name": "net2"})[0] == 200
    assert _calls()[-2][3] == {"Name": "net2", "Driver": "bridge", "Options": {}}
    assert _post(client, "/networks", {"name": "net3", "options": None})[0] == 200


def test_a_network_needs_a_name_and_a_name_nobody_has(client):
    fake_engine(networks=[network("bridge")])
    assert _post(client, "/networks", {}) == (400, {"error": "name is required"})
    code, body = _post(client, "/networks", {"name": "bridge"})
    assert code == 400 and body["error"].startswith("Docker create network failed: ") and "already exists" in body["error"]
    code, body = _post(client, "/networks", {"name": "x", "options": [1]})
    assert (code, body) == (400, {"error": "Docker create network failed: options must be a dictionary"})


def test_remove_a_network_by_name_or_id(client):
    n = network("net1")
    fake_engine(networks=[network("bridge"), n, network("net2")])
    assert _post(client, "/networks/net1/remove") == (200, {"ok": True, "network": "net1"})
    assert _calls() == [("GET", "/networks/net1", {}, None), ("DELETE", "/networks/" + n["Id"], {}, None)]
    assert _post(client, "/networks/" + network("net2")["Id"][:12] + "/remove")[0] == 200
    assert [x["Name"] for x in engine_read()["networks"]] == ["bridge"]
    assert _post(client, "/networks/zzz/remove") == (400, {"error": "Network zzz not found"})
    code, body = _post(client, "/networks/bridge/remove")
    assert code == 400 and body["error"].startswith("Docker API error: ") and "pre-defined" in body["error"]


def test_connect_and_disconnect_a_container(client):
    c = container("web", networks={})
    n = network("net1")
    fake_engine(containers=[c], networks=[n])
    assert _post(client, "/networks/net1/connect", {"container_id": "web", "ip": "172.20.0.9"}) == (200, {"ok": True, "network": "net1", "container": "web"})
    assert _calls() == [("GET", "/networks/net1", {}, None), ("GET", "/containers/web/json", {}, None),
                        ("POST", "/networks/" + n["Id"] + "/connect", {}, {"Container": c["Id"], "EndpointConfig": {"IPAMConfig": {"IPv4Address": "172.20.0.9"}}})]
    assert engine_read()["containers"][0]["NetworkSettings"]["Networks"]["net1"]["IPAddress"] == "172.20.0.9"
    assert _post(client, "/networks/net1/disconnect", {"container_id": "web", "force": True}) == (200, {"ok": True, "network": "net1", "container": "web"})
    assert _calls()[-1] == ("POST", "/networks/" + n["Id"] + "/disconnect", {}, {"Container": c["Id"], "Force": True})
    assert _post(client, "/networks/net1/connect", {"container_id": c["Id"][:12]})[1]["container"] == c["Id"][:12]
    assert _calls()[-1][3] == {"Container": c["Id"], "EndpointConfig": {}}
    assert _post(client, "/networks/net1/disconnect", {"container_id": "web"})[0] == 200
    assert _calls()[-1][3] == {"Container": c["Id"]}


def test_what_cannot_be_connected(client):
    c = container("web", networks={})
    fake_engine(containers=[c], networks=[network("net1")])
    assert _post(client, "/networks/net1/connect", {}) == (400, {"error": "container_id is required"})
    assert _post(client, "/networks/net1/disconnect", {}) == (400, {"error": "container_id is required"})
    assert engine_requests() == []
    for path, body in (("/networks/zzz/connect", {"container_id": "web"}), ("/networks/net1/connect", {"container_id": "zzz"}),
                       ("/networks/zzz/disconnect", {"container_id": "web"}), ("/networks/net1/disconnect", {"container_id": "zzz"})):
        code, answer = _post(client, path, body)
        assert code == 400 and answer["error"].startswith("404") and "Not Found" in answer["error"], path        # the Docker library's own words, with no prefix
    code, answer = _post(client, "/networks/net1/disconnect", {"container_id": "web"})
    assert code == 400 and answer["error"].startswith("Docker API error: ") and "is not connected" in answer["error"]
    _post(client, "/networks/net1/connect", {"container_id": "web"})
    code, answer = _post(client, "/networks/net1/connect", {"container_id": "web"})
    assert code == 400 and answer["error"].startswith("Docker API error: ") and "already exists" in answer["error"]
    code, answer = _post(client, "/networks/net1/remove")
    assert code == 400 and answer["error"].startswith("Docker API error: ") and "active endpoints" in answer["error"]


# ------------------------------------------------------------------ volumes

def test_create_and_remove_a_volume(client):
    fake_engine()
    assert _post(client, "/volumes", {"name": "vol1", "driver": "local", "options": {"type": "tmpfs"}}) == (200, {"ok": True, "name": "vol1"})
    assert _calls() == [("POST", "/volumes/create", {}, {"Name": "vol1", "Driver": "local", "DriverOpts": {"type": "tmpfs"}})]
    assert _post(client, "/volumes", {"name": "vol2"})[0] == 200
    assert _calls()[-1][3] == {"Name": "vol2", "Driver": "local", "DriverOpts": {}}
    assert _post(client, "/volumes", {}) == (400, {"error": "name is required"})
    assert _post(client, "/volumes/vol1/remove", {"force": True}) == (200, {"ok": True, "volume": "vol1"})
    assert _calls()[-2:] == [("GET", "/volumes/vol1", {}, None), ("DELETE", "/volumes/vol1", {}, None)]
    assert [v["Name"] for v in engine_read()["volumes"]] == ["vol2"]


def test_a_volume_in_use_or_not_there(client):
    fake_engine(volumes=[volume("data")], containers=[container("web", mounts=[{"Type": "volume", "Name": "data", "Source": "/x", "Destination": "/d", "RW": True}])])
    code, body = _post(client, "/volumes/data/remove")
    assert code == 400 and body["error"].startswith("Docker API error: ") and "volume is in use" in body["error"]
    assert _post(client, "/volumes/zzz/remove") == (400, {"error": "Volume zzz not found"})


# ------------------------------------------------------------------ the big clean-up

def _stuff():
    used = volume("used")
    fake_engine(containers=[container("up", mounts=[{"Type": "volume", "Name": "used", "Source": "/x", "Destination": "/d", "RW": True}]), container("down", status="exited")],
                images=[image(["a:1"], seed="a", size=500), image([], seed="d", size=300)], networks=[network("bridge"), network("lonely")],
                volumes=[used, volume("spare")], reclaim={"containers": 10, "volumes": 20, "builder": 40})


def test_prune_everything_unused_but_not_volumes(client):
    _stuff()
    code, body = _post(client, "/system/prune")
    assert code == 200 and body["ok"] is True
    state = engine_read()
    assert [c["Name"] for c in state["containers"]] == ["/up"] and [n["Name"] for n in state["networks"]] == ["bridge"] and len(state["volumes"]) == 2
    assert len(body["containers_deleted"]) == 1 and body["space_reclaimed"] == 10 + 500 + 300 + 40          # a:1 is used by no container, so it goes too (dangling=false)
    assert [(m, p) for m, p, q, b in _calls()] == [("POST", "/containers/prune"), ("POST", "/images/prune"), ("POST", "/networks/prune"), ("POST", "/build/prune")]
    assert json.loads(_calls()[1][2]["filters"]) == {"dangling": ["false"]}


def test_prune_what_was_asked_for(client):
    _stuff()
    code, body = _post(client, "/system/prune", {"volumes": True, "containers": False, "images": False, "networks": False, "builder": False})
    assert code == 200 and body == {"ok": True, "containers_deleted": [], "images_deleted": [], "space_reclaimed": 20}
    assert [(m, p) for m, p, q, b in _calls()] == [("POST", "/volumes/prune")]
    assert [v["Name"] for v in engine_read()["volumes"]] == ["used"]
    assert _post(client, "/system/prune", {"containers": 0, "images": 0, "networks": 0, "builder": 0})[1]["space_reclaimed"] == 0
    assert len(_calls()) == 1


def test_a_prune_that_fails_part_way_says_so(client):
    _stuff()
    fake_engine(containers=[container("down", status="exited")], fail={"/networks/prune": "no networks today"})
    code, body = _post(client, "/system/prune")
    assert code == 400 and body["error"].startswith("Docker system prune failed: ") and "no networks today" in body["error"]
    assert engine_read()["containers"] == []                                      # what ran before the failure stays done
    assert [(m, p) for m, p, q, b in _calls()] == [("POST", "/containers/prune"), ("POST", "/images/prune"), ("POST", "/networks/prune")]


def test_volume_options_must_be_an_object(client):
    fake_engine()
    assert _post(client, "/volumes", {"name": "v", "options": ["a"]}) == (400, {"error": "Docker create volume failed: driver_opts must be a dictionary"})
    assert _post(client, "/volumes", {"name": "v", "options": ""})[0] == 200
    assert engine_requests()[-1]["body"]["DriverOpts"] == {}
