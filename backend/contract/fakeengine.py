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
        self.send_response(status)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Api-Version", "1.44")
        self.send_header("Server", "Docker/27.0.0 (linux)")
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
                return
        self.fail(404, f"page not found: {self.command} {path}")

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


if __name__ == "__main__":
    if os.path.exists(SOCKET):
        os.remove(SOCKET)
    Server(SOCKET, Handler).serve_forever()
