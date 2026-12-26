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
from urllib.parse import parse_qs, urlsplit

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
        self.answer = (101 if upgrade else 200, data, "application/vnd.docker.raw-stream", "upgrade" if upgrade else chunk)

    def send_answer(self):
        status, data, ctype, how = self.answer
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
        path = re.sub(r"^/v[0-9.]+", "", url.path)
        query = {k: v[-1] for k, v in parse_qs(url.query, keep_blank_values=True).items()}
        length = int(self.headers.get("Content-Length") or 0)
        raw = self.rfile.read(length) if length else b""
        try:
            body = json.loads(raw) if raw else None
        except ValueError:
            body = None
        with LOCK:
            with open(LOG, "a") as f:
                f.write(json.dumps({"method": self.command, "path": path, "query": query, "body": body}) + "\n")
            state = load()
        stall = state.get("stall", {})
        for prefix, seconds in stall.items():
            if path.startswith(prefix):
                time.sleep(seconds)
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
    i = find(s["images"], "Id", m.group(1))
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
    h.stream(data, upgrade=self_upgrade(h))


def self_upgrade(h):
    return (h.headers.get("Upgrade") or "").lower() == "tcp"


@route("GET", "/exec/([^/]+)/json")
def exec_json(h, s, m, q, b):
    e = s.get("execs", {}).get(m.group(1))
    if not e:
        return h.fail(404, f"No such exec instance: {m.group(1)}") or False
    h.reply(200, {"ID": m.group(1), "Running": False, "ExitCode": e.get("exit"), "ContainerID": e["container"]})
    return False


if __name__ == "__main__":
    if os.path.exists(SOCKET):
        os.remove(SOCKET)
    Server(SOCKET, Handler).serve_forever()
