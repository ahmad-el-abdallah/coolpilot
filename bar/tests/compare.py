#!/usr/bin/env python3
"""Checks that coolpilot-bar prints the same as `coolpilot bar` (backend/coolpilot/cli.py), on fixed data.

    python3 bar/tests/compare.py path/to/coolpilot-bar [path/to/coolpilotd]

Two tiny fake services answer with the same fixed status answers: HTTP on a free port for the Python command,
and a Unix socket (JSON lines, kept open like coolpilotd) for coolpilot-bar. Their JSON is compared as data
(not as bytes: Python escapes the icon, Qt doesn't). Only the words of the "service is down" reason may differ.
When a coolpilotd binary is also given, coolpilot-bar is checked against the real C++ service on the fake machine.
Exit 0 when everything matches.
"""
import json
import os
import socket
import subprocess
import sys
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, HTTPServer

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
ICON = "\U000F0210"
BASE = {"device": "X", "profile": "balanced", "stability": False, "cpu_temp": 51.2, "cpu_mhz": 2345.6,
        "gpu_state": "active", "gpu_temp": 60, "fans": [3000, 2900], "fan_mode": "default", "battery": 80,
        "ac": True, "charge_limit": 80, "full_once": False, "new_crash": False}
CASES = {
    "running": BASE,
    "stability and crash": {**BASE, "stability": True, "new_crash": True, "profile": "quiet", "gpu_state": "suspended"},
    "rounds half to even (52.5, 53.5)": {**BASE, "cpu_temp": 52.5, "gpu_temp": 53.5},
    "turbo, charging once": {**BASE, "profile": "performance", "full_once": True, "ac": False},
    "unknown profile": {**BASE, "profile": "custom"},
    "nulls and missing": {"device": "Y", "profile": None, "cpu_temp": None, "cpu_mhz": None, "gpu_state": None,
                          "fans": [None, 4100], "battery": None, "charge_limit": None, "ac": None},
    "no fans": {**BASE, "fans": []},
}
current = {"status": BASE, "reply": None}


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.0"

    def do_GET(self):
        ok_host = self.headers.get("Host") == f"127.0.0.1:{self.server.server_port}"
        if self.path == "/" and ok_host:
            body, code, kind = b'<html><head><meta name="coolpilot-token" content="t0k"></head></html>', 200, "text/html"
        elif self.path == "/api/status?crash=1" and ok_host and self.headers.get("X-CoolPilot-Token") == "t0k":
            body, code, kind = json.dumps(current["status"]).encode(), 200, "application/json"
        else:
            body, code, kind = b'{"error": "forbidden"}', 403, "application/json"
        self.send_response(code)
        self.send_header("Content-Type", kind)
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


class FakeUnixServer:
    """One-line JSON server on AF_UNIX that keeps each connection open until the caller closes it, as coolpilotd does."""

    def __init__(self, path):
        self.path = path
        self.stop = threading.Event()
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.sock.bind(path)
        self.sock.listen(16)
        self.sock.settimeout(0.2)
        self.thread = threading.Thread(target=self._serve, daemon=True)
        self.thread.start()

    def _serve(self):
        while not self.stop.is_set():
            try:
                conn, _ = self.sock.accept()
            except socket.timeout:
                continue
            except OSError:
                break
            threading.Thread(target=self._handle, args=(conn,), daemon=True).start()

    def _handle(self, conn):
        with conn:
            conn.settimeout(2.0)
            buf = b""
            while b"\n" not in buf:
                chunk = conn.recv(4096)
                if not chunk:
                    return
                buf += chunk
            line = buf.split(b"\n", 1)[0]
            if current["reply"] is not None:
                raw = current["reply"]
            else:
                try:
                    req = json.loads(line)
                except ValueError:
                    req = {}
                if req.get("method") == "GET" and req.get("path") == "/api/status?crash=1":
                    ans = {"status": 200, "body": current["status"]}
                else:
                    ans = {"status": 403, "body": {"error": "forbidden"}}
                raw = json.dumps(ans).encode() + b"\n"
            conn.sendall(raw)
            # Stay open until the client closes: coolpilot-bar must stop at '\n', not wait for EOF.
            try:
                while conn.recv(64):
                    pass
            except OSError:
                pass

    def close(self):
        self.stop.set()
        self.sock.close()
        self.thread.join(2)
        if os.path.exists(self.path):
            os.unlink(self.path)


def run(argv, port=None, sock=None, python_path=None, extra_env=None):
    env = dict(os.environ)
    if port is not None:
        env["COOLPILOT_PORT"] = str(port)
    if sock is not None:
        env["COOLPILOT_SOCKET"] = sock
    if python_path:
        env["PYTHONPATH"] = python_path
    if extra_env:
        env.update(extra_env)
    r = subprocess.run(argv, env=env, capture_output=True, timeout=20)
    assert r.returncode == 0, (r.returncode, r.stdout, r.stderr)
    out = r.stdout.decode("utf-8")
    assert out.count("\n") == 1, out
    return json.loads(out)


def check_against_service(binary, service):
    sys.path.insert(0, os.path.join(ROOT, "backend", "contract"))
    import faketree  # noqa: E402
    faketree.reset()
    sock = os.path.join(faketree.RUN_USER, "bar-e2e.sock")
    env = {"PATH": faketree.BIN, "HOME": faketree.CONF, "COOLPILOT_SOCKET": sock, "COOLPILOT_SYSFS_ROOT": faketree.ROOT,
           "COOLPILOT_CONFIG_DIR": faketree.CONF, "COOLPILOT_DATA_DIR": faketree.DATA, "COOLPILOT_DIAG_DIR": faketree.DIAG,
           "COOLPILOT_RUN_USER": faketree.RUN_USER, "COOLPILOT_SESSION_HOME": faketree.SESSION_HOME,
           "DOCKER_HOST": "unix://" + os.path.join(faketree.RUN_USER, "no-docker.sock"), "COOLPILOT_BLACKBOX_INTERVAL": "3600",
           "COOLPILOT_DISPLAY_WATCH_INTERVAL": "3600"}
    proc = subprocess.Popen([service], env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    try:
        for _ in range(100):
            if os.path.exists(sock) or proc.poll() is not None:
                break
            time.sleep(0.05)
        bar = run([binary], sock=sock)
    finally:
        proc.terminate()
        out, _ = proc.communicate(timeout=10)
    text = out.decode("utf-8", "replace")
    ok = (bar.get("class") == "normal" and bar.get("alt") == "balanced"
          and bar.get("text", "").startswith(ICON + " ") and bar.get("text", "").endswith("°")
          and "Sanitizer" not in text and "runtime error" not in text)
    print(("ok    " if ok else "FAIL  ") + "against real coolpilotd")
    if not ok:
        print(json.dumps(bar, ensure_ascii=False, indent=1))
        if text:
            print(text[-800:])
    return 0 if ok else 1


def main(binary, service=None):
    server = HTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    port = server.server_port
    tmp = tempfile.TemporaryDirectory(prefix="coolpilot-bar-")
    sock = os.path.join(tmp.name, "socket")
    unix_server = FakeUnixServer(sock)
    python = [sys.executable, "-m", "coolpilot.cli", "bar"]
    backend = os.path.join(ROOT, "backend")
    failed = 0
    try:
        for name, status in CASES.items():
            current["status"] = status
            current["reply"] = None
            a = run(python, port=port, python_path=backend)
            b = run([binary], sock=sock)
            print(("ok    " if a == b else "FAIL  ") + name)
            if a != b:
                failed += 1
                print(json.dumps(a, ensure_ascii=False, indent=1), json.dumps(b, ensure_ascii=False, indent=1), sep="\n")

        # UTF-8 output even in a C locale
        current["status"] = BASE
        current["reply"] = None
        a = run(python, port=port, python_path=backend)
        b = run([binary], sock=sock, extra_env={"LANG": "C", "LC_ALL": "C"})
        print(("ok    " if a == b else "FAIL  ") + "C locale")
        failed += a != b

        # Service refusal (403) surfaces the service's own words
        current["reply"] = b'{"status": 403, "body": {"error": "not allowed"}}\n'
        b = run([binary], sock=sock)
        ok = b == {"text": ICON + " !", "tooltip": "CoolPilot: not allowed", "class": "error"}
        print(("ok    " if ok else "FAIL  ") + "refusal (403)")
        failed += not ok

        # Unreadable JSON from the socket still prints error JSON and exits 0
        current["reply"] = b"not-json\n"
        b = run([binary], sock=sock)
        ok = b == {"text": ICON + " !", "tooltip": "CoolPilot: unreadable answer", "class": "error"}
        print(("ok    " if ok else "FAIL  ") + "unreadable answer")
        failed += not ok
    finally:
        server.shutdown()
        server.server_close()
        unix_server.close()

    # Nothing listens any more: both must still print valid JSON of the error class.
    a = run(python, port=port, python_path=backend)
    b = run([binary], sock=sock)
    same = {k: v for k, v in a.items() if k != "tooltip"} == {k: v for k, v in b.items() if k != "tooltip"}
    same = same and b["tooltip"].startswith(f"CoolPilot: CoolPilot isn't running ({sock}:")
    print(("ok    " if same else "FAIL  ") + "service down")
    failed += not same
    tmp.cleanup()

    if service:
        failed += check_against_service(binary, service)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else None))
