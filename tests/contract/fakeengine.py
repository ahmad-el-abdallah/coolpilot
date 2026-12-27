#!/usr/bin/env python3
"""A fake Docker Engine for the contract tests: the Engine's HTTP API on a Unix socket, standard library only.

    fakeengine.py <socket> <state.json> <requests.log>

The state (containers, images, networks, volumes, stats, and a few switches) is one JSON file the tests write and read; every request is added to
the log as one JSON line {method, path, query, body}. Every answer closes the connection (HTTP/1.0), so a client never keeps a connection to an
Engine that was stopped between two tests. Only what CoolPilot asks for is here, shaped like the real Engine's answers (the version prefix /v1.xx is optional).
"""
import json
import os
import re
import socketserver
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, HTTPServer
from urllib.parse import parse_qs, unquote, urlsplit

SOCKET, STATE, LOG = sys.argv[1:4]
LOCK = threading.Lock()
ROUTES = []


def route(method, pattern):
    def add(fn):
        ROUTES.append((method, re.compile("^" + pattern + "$"), fn))
        return fn
    return add


def load():
    with open(STATE) as f:
        return json.load(f)


def save(state):
    tmp = STATE + ".part"
    with open(tmp, "w") as f:
        json.dump(state, f)
    os.replace(tmp, STATE)


class Missing(Exception):
    pass


def find(items, key, ref):
    """An object by full id, id prefix or name, like the Engine."""
    for it in items:
        if ref in (it.get("Id"), str(it.get("Name", "")).lstrip("/")) and ref:
            return it
    hits = [it for it in items if ref and it.get("Id", "").replace("sha256:", "").startswith(ref.replace("sha256:", ""))]
    if len(hits) == 1:
        return hits[0]
    return None


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.0"

    def log_message(self, *a):
        pass

    def reply(self, status, body=None, raw=None, ctype="application/json"):   # maps are written sorted, as Go does
        data = raw if raw is not None else (json.dumps(body, sort_keys=True).encode() if body is not None else b"")
        self.answer = (status, data, ctype, None)   # sent once the state is saved: a test that reads the state after the answer must see the change

    def stream(self, data, upgrade=False, chunk=7):
        """A stream of frames: chunked in small pieces the way the Engine writes logs (so a frame can be cut anywhere), or after a 101 when the client asked to upgrade."""
        self.answer = (101 if upgrade else 200, data, "application/vnd.docker.raw-stream", "hijack" if upgrade == "hijack" else "upgrade" if upgrade else chunk)

    def send_answer(self):
        status, data, ctype, how = self.answer
        if how == "hijack":
            # what dockerd writes to a command's output when the client did not ask to upgrade: a bare 200, no length and no chunks, the bytes, then the connection closes
            self.wfile.write(b"HTTP/1.1 200 OK\r\nContent-Type: application/vnd.docker.multiplexed-stream\r\n\r\n")
            self.wfile.flush()
            time.sleep(0.1)
            self.wfile.write(data)
            return
        if how == "upgrade":
            self.wfile.write(b"HTTP/1.1 101 UPGRADED\r\nContent-Type: application/vnd.docker.raw-stream\r\nConnection: Upgrade\r\nUpgrade: tcp\r\n\r\n")
            self.wfile.flush()
            time.sleep(0.1)   # the output of a command comes after the headers; a client that read both in one go would lose it in its buffer
            self.wfile.write(data)
            return
        if how:
            self.protocol_version = "HTTP/1.1"
        self.send_response(status)
        self.send_header("Content-Type", ctype)
        self.send_header("Api-Version", "1.44")
        self.send_header("Server", "Docker/27.0.0 (linux)")
        if how:
            self.send_header("Transfer-Encoding", "chunked")
            self.send_header("Connection", "close")
            self.end_headers()
            for i in range(0, len(data), how):
                piece = data[i:i + how]
                self.wfile.write(b"%x\r\n" % len(piece) + piece + b"\r\n")
            self.wfile.write(b"0\r\n\r\n")
            return
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(data)

    def fail(self, status, message):
        self.reply(status, {"message": message})

    def handle_any(self):
        url = urlsplit(self.path)
        path = unquote(re.sub(r"^/v[0-9.]+", "", url.path))   # the Engine reads %40 as @
        query = {k: v[-1] for k, v in parse_qs(url.query, keep_blank_values=True).items()}
        length = int(self.headers.get("Content-Length") or 0)
        raw = self.rfile.read(length) if length else b""
        try:
            body = json.loads(raw) if raw else None
        except ValueError:
            body = None
        with LOCK:
            with open(LOG, "a") as f:
                f.write(json.dumps({"method": self.command, "path": path, "query": query, "body": body,
                                    "auth": self.headers.get("X-Registry-Auth")}) + "\n")
            state = load()
        stall = state.get("stall", {})
        for prefix, seconds in stall.items():
            if path.startswith(prefix):
                time.sleep(seconds)
        broken = state.get("fail", {}).get(path)
        if broken:
            self.fail(500, broken)
            self.send_answer()
            return
        for method, pattern, fn in ROUTES:
            m = pattern.match(path)
            if method == self.command and m:
                with LOCK:
                    state = load()
                    done = fn(self, state, m, query, body)
                    if done is not False:
                        save(state)
                self.send_answer()
                return
        self.fail(404, f"page not found: {self.command} {path}")
        self.send_answer()

    do_GET = do_POST = do_DELETE = do_HEAD = do_PUT = handle_any


class Server(socketserver.ThreadingMixIn, HTTPServer):
    address_family = 1   # AF_UNIX
    daemon_threads = True

    def server_bind(self):
        self.socket.bind(self.server_address)
        self.server_name, self.server_port = "fake", 0

    def get_request(self):
        conn, _ = self.socket.accept()
        return conn, ("", 0)


# ---------------------------------------------------------------- the Engine

@route("GET", "/_ping")
def ping(h, s, m, q, b):
    h.reply(200, raw=b"OK", ctype="text/plain")
    return False


@route("HEAD", "/_ping")
def ping_head(h, s, m, q, b):
    h.reply(200, raw=b"", ctype="text/plain")
    return False


@route("GET", "/version")
def version(h, s, m, q, b):
    h.reply(200, {"Version": "27.0.0", "ApiVersion": "1.44", "MinAPIVersion": "1.24", "Os": "linux", "Arch": "amd64"})
    return False


@route("GET", "/containers/json")
def containers_json(h, s, m, q, b):
    show_all = q.get("all", "0") in ("1", "true")
    out = []
    for c in s["containers"]:
        if show_all or c["State"]["Running"]:
            out.append({"Id": c["Id"], "Names": ["/" + c["Name"].lstrip("/")], "Image": c["Config"]["Image"], "State": c["State"]["Status"]})
    h.reply(200, out)
    return False


@route("GET", "/containers/([^/]+)/json")
def container_json(h, s, m, q, b):
    c = find(s["containers"], "Id", m.group(1))
    if not c:
        return h.fail(404, f"No such container: {m.group(1)}") or False
    h.reply(200, c)
    return False


@route("GET", "/containers/([^/]+)/stats")
def container_stats(h, s, m, q, b):
    c = find(s["containers"], "Id", m.group(1))
    if not c:
        return h.fail(404, f"No such container: {m.group(1)}") or False
    st = s.get("stats", {}).get(c["Id"])
    if st is None:
        return h.fail(500, "stats are not available") or False
    h.reply(200, st)
    return False


@route("GET", "/images/json")
def images_json(h, s, m, q, b):
    h.reply(200, [{"Id": i["Id"], "RepoTags": i.get("RepoTags"), "Size": i.get("Size", 0)} for i in s["images"]])
    return False


@route("GET", "/images/(.+)/json")
def image_json(h, s, m, q, b):
    i = _image(s, m.group(1))
    if not i:
        return h.fail(404, f"No such image: {m.group(1)}") or False
    h.reply(200, i)
    return False


@route("GET", "/networks")
def networks_json(h, s, m, q, b):
    h.reply(200, s["networks"])
    return False


@route("GET", "/networks/([^/]+)")
def network_json(h, s, m, q, b):
    n = find(s["networks"], "Id", m.group(1))
    if not n:
        return h.fail(404, f"network {m.group(1)} not found") or False
    h.reply(200, n)
    return False


@route("GET", "/volumes")
def volumes_json(h, s, m, q, b):
    h.reply(200, {"Volumes": s["volumes"], "Warnings": None})
    return False


@route("GET", "/volumes/([^/]+)")
def volume_json(h, s, m, q, b):
    v = next((v for v in s["volumes"] if v["Name"] == m.group(1)), None)
    if not v:
        return h.fail(404, f"get {m.group(1)}: no such volume") or False
    h.reply(200, v)
    return False


@route("GET", "/system/df")
def system_df(h, s, m, q, b):
    h.reply(200, s["df"])
    return False


# ---- what the actions change (answers as the Engine gives them: 204 done, 304 already so, 409 not possible now, 404 no such container)

def _container(h, s, m):
    c = find(s["containers"], "Id", m.group(1))
    if not c:
        h.fail(404, f"No such container: {m.group(1)}")
    return c


def _name(c):
    return c["Name"].lstrip("/")


@route("POST", "/containers/([^/]+)/start")
def container_start(h, s, m, q, b):
    c = _container(h, s, m)
    if not c:
        return False
    if c["State"]["Running"]:
        return h.reply(304) or False
    c["State"].update(Status="running", Running=True, Paused=False, ExitCode=0)
    h.reply(204)


@route("POST", "/containers/([^/]+)/stop")
def container_stop(h, s, m, q, b):
    c = _container(h, s, m)
    if not c:
        return False
    if not c["State"]["Running"]:
        return h.reply(304) or False
    c["State"].update(Status="exited", Running=False, Paused=False, ExitCode=137)
    h.reply(204)


@route("POST", "/containers/([^/]+)/restart")
def container_restart(h, s, m, q, b):
    c = _container(h, s, m)
    if not c:
        return False
    c["State"].update(Status="running", Running=True, Paused=False, ExitCode=0)
    h.reply(204)


@route("POST", "/containers/([^/]+)/pause")
def container_pause(h, s, m, q, b):
    c = _container(h, s, m)
    if not c:
        return False
    if not c["State"]["Running"] or c["State"]["Paused"]:
        return h.fail(409, f"Container {c['Id']} is not running" if not c["State"]["Running"] else f"Container {c['Id']} is already paused") or False
    c["State"].update(Status="paused", Paused=True)
    h.reply(204)


@route("POST", "/containers/([^/]+)/unpause")
def container_unpause(h, s, m, q, b):
    c = _container(h, s, m)
    if not c:
        return False
    if not c["State"]["Paused"]:
        return h.fail(409, f"Container {c['Id']} is not paused") or False
    c["State"].update(Status="running", Paused=False)
    h.reply(204)


@route("POST", "/containers/([^/]+)/kill")
def container_kill(h, s, m, q, b):
    c = _container(h, s, m)
    if not c:
        return False
    if not c["State"]["Running"]:
        return h.fail(409, f"Container {c['Id']} is not running") or False
    if q.get("signal", "SIGKILL") not in ("SIGKILL", "KILL", "9", "SIGTERM", "TERM", "15", "SIGHUP", "HUP", "1"):
        return h.fail(500, f"Error response from daemon: Invalid signal: {q.get('signal')}") or False
    c["State"].update(Status="exited", Running=False, Paused=False, ExitCode=137)
    h.reply(204)


@route("DELETE", "/containers/([^/]+)")
def container_remove(h, s, m, q, b):
    c = _container(h, s, m)
    if not c:
        return False
    if c["State"]["Running"] and q.get("force", "0") not in ("1", "true", "True"):
        return h.fail(409, f"cannot remove container \"/{_name(c)}\": container is running: stop the container before removing or force remove") or False
    s["containers"] = [x for x in s["containers"] if x is not c]
    h.reply(204)


@route("POST", "/containers/([^/]+)/update")
def container_update(h, s, m, q, b):
    c = _container(h, s, m)
    if not c:
        return False
    for key, value in (b or {}).items():
        c["HostConfig"][key] = value
    h.reply(200, {"Warnings": []})


def frames(parts):
    """[(stream, bytes)] as the Engine multiplexes them: an 8 byte header (stream 1 or 2, three zeros, the length) then the bytes."""
    import struct
    return b"".join(struct.pack(">BxxxI", 1 if stream == "stdout" else 2, len(data)) + data for stream, data in parts)


@route("GET", "/containers/([^/]+)/logs")
def container_logs(h, s, m, q, b):
    c = _container(h, s, m)
    if not c:
        return False
    lines = s.get("logs", {}).get(c["Id"], [])      # [[seconds, "stdout"|"stderr", text], ...]
    if q.get("since"):
        lines = [l for l in lines if l[0] >= float(q["since"])]
    if q.get("until"):
        lines = [l for l in lines if l[0] <= float(q["until"])]
    if q.get("tail", "all") != "all":
        lines = lines[-int(q["tail"]):] if int(q["tail"]) > 0 else []
    parts = []
    for seconds, stream, text in lines:
        stamp = time.strftime("%Y-%m-%dT%H:%M:%S", time.gmtime(seconds)) + ".%09dZ" % int((seconds % 1) * 1e9)
        parts.append((stream, ((stamp + " ") if q.get("timestamps") in ("1", "true", "True") else "").encode() + text.encode("utf-8", "surrogateescape")))
    if c["Config"].get("Tty"):
        h.stream(b"".join(d for _, d in parts))
    else:
        h.stream(frames(parts))
    return False


@route("POST", "/containers/([^/]+)/exec")
def exec_create(h, s, m, q, b):
    c = _container(h, s, m)
    if not c:
        return False
    if not c["State"]["Running"]:
        return h.fail(409, f"Container {c['Id']} is not running") or False
    import hashlib
    eid = hashlib.sha256(f"exec{len(s.setdefault('execs', {}))}{c['Id']}".encode()).hexdigest()
    s["execs"][eid] = {"container": c["Id"], "create": b, "started": None}
    h.reply(201, {"Id": eid})


@route("POST", "/exec/([^/]+)/start")
def exec_start(h, s, m, q, b):
    e = s.get("execs", {}).get(m.group(1))
    if not e:
        return h.fail(404, f"No such exec instance: {m.group(1)}") or False
    e["started"] = b
    if (b or {}).get("Detach"):
        return h.reply(200, raw=b"", ctype="text/plain")
    cmd = e["create"].get("Cmd")
    result = s.get("exec_results", {}).get(cmd if isinstance(cmd, str) else " ".join(cmd), {"stdout": "", "stderr": "", "exit": 0})
    e["exit"] = result.get("exit", 0)
    parts = [("stdout", result.get("stdout", "").encode("utf-8", "surrogateescape")), ("stderr", result.get("stderr", "").encode("utf-8", "surrogateescape"))]
    parts = [(k, d) for k, d in parts if d]
    if (b or {}).get("Tty"):
        data = b"".join(d for _, d in parts)
    else:
        data = frames(parts)
    h.stream(data, upgrade=True if self_upgrade(h) else "hijack")


def self_upgrade(h):
    return (h.headers.get("Upgrade") or "").lower() == "tcp"


@route("GET", "/exec/([^/]+)/json")
def exec_json(h, s, m, q, b):
    e = s.get("execs", {}).get(m.group(1))
    if not e:
        return h.fail(404, f"No such exec instance: {m.group(1)}") or False
    h.reply(200, {"ID": m.group(1), "Running": False, "ExitCode": e.get("exit"), "ContainerID": e["container"]})
    return False


# ---- images, networks, volumes: pulling, removing, pruning

def _image(s, ref):
    for i in s["images"]:
        if ref == i["Id"] or ref in (i.get("RepoTags") or []) or (ref and i["Id"].replace("sha256:", "").startswith(ref.replace("sha256:", ""))):
            return i
    return None


@route("POST", "/images/create")
def image_pull(h, s, m, q, b):
    tag = q.get("tag", "")
    ref = q.get("fromImage", "") + (("@" if tag.startswith("sha256:") else ":") + tag if tag else "")
    wanted = s.get("registry", {}).get(ref)
    if wanted is None:
        return h.fail(404, f"pull access denied for {q.get('fromImage')}, repository does not exist or may require 'docker login': denied: requested access to the resource is denied") or False
    lines = [{"status": f"Pulling from library/{q.get('fromImage')}", "id": q.get("tag", "")}, {"status": "Pulling fs layer", "progressDetail": {}, "id": "aaa"}]
    if wanted.get("stream_error"):
        lines.append({"errorDetail": {"message": wanted["stream_error"]}, "error": wanted["stream_error"]})
    else:
        if not _image(s, ref):
            s["images"].append(dict(wanted, RepoTags=[ref]))
        lines.append({"status": f"Status: Downloaded newer image for {ref}"})
    h.stream("".join(json.dumps(l) + "\r\n" for l in lines).encode(), chunk=11)


@route("DELETE", "/images/(.+)")
def image_remove(h, s, m, q, b):
    i = _image(s, m.group(1))
    if not i:
        return h.fail(404, f"No such image: {m.group(1)}") or False
    users = [c for c in s["containers"] if c["Config"]["Image"] in (i.get("RepoTags") or []) or c["Config"]["Image"] == i["Id"]]
    if users and q.get("force", "0") not in ("1", "true", "True"):
        return h.fail(409, f"conflict: unable to delete {i['Id'].replace('sha256:', '')[:12]} (must be forced) - image is being used by {'running' if users[0]['State']['Running'] else 'stopped'} container {users[0]['Id'][:12]}") or False
    out = []
    ref = m.group(1)
    if ref in (i.get("RepoTags") or []) and len(i["RepoTags"]) > 1:
        i["RepoTags"].remove(ref)
        out.append({"Untagged": ref})
    else:
        for t in i.get("RepoTags") or []:
            out.append({"Untagged": t})
        out.append({"Deleted": i["Id"]})
        s["images"] = [x for x in s["images"] if x is not i]
    h.reply(200, out)


def _reclaim(s, kind, default=0):
    return s.get("reclaim", {}).get(kind, default)


@route("POST", "/images/prune")
def images_prune(h, s, m, q, b):
    filters = json.loads(q.get("filters", "{}"))
    dangling_only = filters.get("dangling", ["true"]) != ["false"]
    used = {c["Config"]["Image"] for c in s["containers"]}
    gone = [i for i in s["images"] if (not i.get("RepoTags") if dangling_only else not set(i.get("RepoTags") or []) & used)]
    s["images"] = [i for i in s["images"] if i not in gone]
    h.reply(200, {"ImagesDeleted": [{"Deleted": i["Id"]} for i in gone] or None, "SpaceReclaimed": _reclaim(s, "images", sum(i.get("Size", 0) for i in gone))})


@route("POST", "/containers/prune")
def containers_prune(h, s, m, q, b):
    gone = [c for c in s["containers"] if not c["State"]["Running"]]
    s["containers"] = [c for c in s["containers"] if c["State"]["Running"]]
    h.reply(200, {"ContainersDeleted": [c["Id"] for c in gone] or None, "SpaceReclaimed": _reclaim(s, "containers")})


@route("POST", "/networks/prune")
def networks_prune(h, s, m, q, b):
    gone = [n for n in s["networks"] if not n.get("Containers") and n["Name"] not in ("bridge", "host", "none")]
    s["networks"] = [n for n in s["networks"] if n not in gone]
    h.reply(200, {"NetworksDeleted": [n["Name"] for n in gone] or None})


@route("POST", "/volumes/prune")
def volumes_prune(h, s, m, q, b):
    used = {mt.get("Name") for c in s["containers"] for mt in c.get("Mounts", [])}
    gone = [v for v in s["volumes"] if v["Name"] not in used]
    s["volumes"] = [v for v in s["volumes"] if v not in gone]
    h.reply(200, {"VolumesDeleted": [v["Name"] for v in gone] or None, "SpaceReclaimed": _reclaim(s, "volumes")})


@route("POST", "/build/prune")
def build_prune(h, s, m, q, b):
    h.reply(200, {"CachesDeleted": None, "SpaceReclaimed": _reclaim(s, "builder")})


@route("POST", "/networks/create")
def network_create(h, s, m, q, b):
    if any(n["Name"] == b["Name"] for n in s["networks"]):
        return h.fail(409, f"network with name {b['Name']} already exists") or False
    import hashlib
    n = {"Id": hashlib.sha256(("n-" + b["Name"]).encode()).hexdigest(), "Name": b["Name"], "Driver": b.get("Driver", "bridge"), "Scope": "local",
         "Containers": {}, "Options": b.get("Options") or {}}
    s["networks"].append(n)
    h.reply(201, {"Id": n["Id"], "Warning": ""})


@route("DELETE", "/networks/([^/]+)")
def network_remove(h, s, m, q, b):
    n = find(s["networks"], "Id", m.group(1))
    if not n:
        return h.fail(404, f"network {m.group(1)} not found") or False
    if n["Name"] in ("bridge", "host", "none"):
        return h.fail(403, f"{n['Name']} is a pre-defined network and cannot be removed") or False
    if n.get("Containers"):
        return h.fail(403, f"error while removing network: network {n['Name']} id {n['Id'][:12]} has active endpoints") or False
    s["networks"] = [x for x in s["networks"] if x is not n]
    h.reply(204)


@route("POST", "/networks/([^/]+)/connect")
def network_connect(h, s, m, q, b):
    n = find(s["networks"], "Id", m.group(1))
    c = find(s["containers"], "Id", (b or {}).get("Container", ""))
    if not n:
        return h.fail(404, f"network {m.group(1)} not found") or False
    if not c:
        return h.fail(404, f"No such container: {(b or {}).get('Container')}") or False
    if c["Id"] in n.setdefault("Containers", {}):
        return h.fail(403, f"endpoint with name {c['Name'].lstrip('/')} already exists in network {n['Name']}") or False
    n["Containers"][c["Id"]] = {"Name": c["Name"].lstrip("/")}
    ip = (((b or {}).get("EndpointConfig") or {}).get("IPAMConfig") or {}).get("IPv4Address", "172.20.0.5")
    c["NetworkSettings"]["Networks"][n["Name"]] = {"IPAddress": ip, "Gateway": "172.20.0.1", "MacAddress": "02:42:ac:14:00:05"}
    h.reply(200, raw=b"", ctype="text/plain")


@route("POST", "/networks/([^/]+)/disconnect")
def network_disconnect(h, s, m, q, b):
    n = find(s["networks"], "Id", m.group(1))
    c = find(s["containers"], "Id", (b or {}).get("Container", ""))
    if not n:
        return h.fail(404, f"network {m.group(1)} not found") or False
    if not c:
        return h.fail(404, f"No such container: {(b or {}).get('Container')}") or False
    if c["Id"] not in n.get("Containers", {}):
        return h.fail(403, f"container {c['Id']} is not connected to network {n['Name']}") or False
    del n["Containers"][c["Id"]]
    c["NetworkSettings"]["Networks"].pop(n["Name"], None)
    h.reply(200, raw=b"", ctype="text/plain")


@route("POST", "/volumes/create")
def volume_create(h, s, m, q, b):
    name = (b or {}).get("Name")
    if not name:
        return h.fail(400, "volume name is required") or False
    v = next((v for v in s["volumes"] if v["Name"] == name), None)
    if not v:
        v = {"Name": name, "Driver": b.get("Driver") or "local", "Mountpoint": f"/var/lib/docker/volumes/{name}/_data", "Labels": None, "Scope": "local", "Options": b.get("DriverOpts") or None}
        s["volumes"].append(v)
    h.reply(201, v)


@route("DELETE", "/volumes/([^/]+)")
def volume_remove(h, s, m, q, b):
    v = next((v for v in s["volumes"] if v["Name"] == m.group(1)), None)
    if not v:
        return h.fail(404, f"get {m.group(1)}: no such volume") or False
    users = [c for c in s["containers"] if any(mt.get("Name") == v["Name"] for mt in c.get("Mounts", []))]
    if users:
        return h.fail(409, f"remove {v['Name']}: volume is in use - [{users[0]['Id']}]") or False
    s["volumes"] = [x for x in s["volumes"] if x is not v]
    h.reply(204)


if __name__ == "__main__":
    if os.path.exists(SOCKET):
        os.remove(SOCKET)
    Server(SOCKET, Handler).serve_forever()
