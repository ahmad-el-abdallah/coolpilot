"""Starts the service under test and gives the tests a client for it.

The service is a program, started from a command, and the tests only look at what it answers and at the files it writes. They never
import it. The command comes from COOLPILOT_CONTRACT_CMD (default: the Python service, `python -m coolpilot`), so the same tests can be
pointed at another implementation. The environment it gets is part of the contract, and documented in docs/development.md.
"""
import http.client
import json
import urllib.parse
import os
import shlex
import socket
import subprocess
import sys
import time

import pytest

import faketree

TOKEN = "contract-token"
BACKEND = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


class Response:
    """What a request answered, shaped like the Flask test client's so the old tests read the same."""
    def __init__(self, status, headers, data):
        self.status_code, self.headers, self.data = status, headers, data

    def get_json(self):
        return json.loads(self.data) if self.data else None


class Client:
    """Asks the service over TCP with the token. A Unix-socket client with the same three methods will replace this one for the C++ service."""
    def __init__(self, port):
        self.port = port

    def request(self, method, path, json_body=None, headers=None, data=None, content_type=None):
        h = {"X-CoolPilot-Token": TOKEN}
        h.update(headers or {})
        body = None
        if json_body is not None:
            body = json.dumps(json_body).encode()
            h["Content-Type"] = "application/json"
        if data is not None:   # a body sent as it is, for the tests of broken input
            body = data.encode() if isinstance(data, str) else data
            h["Content-Type"] = content_type or "application/octet-stream"
        conn = http.client.HTTPConnection("127.0.0.1", self.port, timeout=30)
        try:
            conn.request(method, urllib.parse.quote(path, safe="/?&=%"), body=body, headers=h)
            r = conn.getresponse()
            return Response(r.status, dict(r.getheaders()), r.read())
        finally:
            conn.close()

    def get(self, path, headers=None):
        return self.request("GET", path, headers=headers)

    def post(self, path, json=None, headers=None, data=None, content_type=None):
        return self.request("POST", path, json_body=({} if json is None and data is None else json), headers=headers, data=data, content_type=content_type)

    def delete(self, path, headers=None):
        return self.request("DELETE", path, headers=headers)


SOCKET_MODE = bool(os.environ.get("COOLPILOT_CONTRACT_SOCKET"))


class SocketClient:
    """The same three methods over the service's Unix socket: one JSON object per line each way.
    A request is {"method", "path", "body"} ("text" instead of "body" for a body that isn't JSON); the answer is {"status", "body"}."""
    def __init__(self, path, port):
        self.path, self.port = path, port

    def request(self, method, path, json_body=None, headers=None, data=None, content_type=None):
        msg = {"method": method, "path": path}
        if data is not None:
            msg["text"] = data if isinstance(data, str) else data.decode("utf-8", "replace")
        elif json_body is not None:
            msg["body"] = json_body
        with socket.socket(socket.AF_UNIX) as s:
            s.settimeout(30)
            s.connect(self.path)
            s.sendall(json.dumps(msg).encode() + b"\n")
            buf = b""
            while not buf.endswith(b"\n"):
                chunk = s.recv(65536)
                if not chunk:
                    break
                buf += chunk
        answer = json.loads(buf)
        return Response(answer["status"], {}, json.dumps(answer.get("body")).encode())

    get = Client.get
    post = Client.post
    delete = Client.delete


def apply_command():
    cmd = os.environ.get("COOLPILOT_CONTRACT_APPLY_CMD")
    return shlex.split(cmd) if cmd else [sys.executable, "-m", "coolpilot.apply_boot"]


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def service_command():
    cmd = os.environ.get("COOLPILOT_CONTRACT_CMD")
    return shlex.split(cmd) if cmd else [sys.executable, "-m", "coolpilot"]


def tools_command(path):
    """The window's own routes (Vibe, Omo Agent, Wipe files) are not the service's: on the socket a test file that sets USES_TOOLS = True talks to coolpilot-tools instead."""
    cmd = os.environ.get("COOLPILOT_CONTRACT_TOOLS_CMD")
    if not cmd:
        pytest.fail("on the socket these tests need coolpilot-tools: build window/ and set COOLPILOT_CONTRACT_TOOLS_CMD=<path to it>")
    return shlex.split(cmd) + ["--socket", path]


def socket_path(port):
    return os.path.join(faketree.RUN_USER, f"coolpilot-{port}.sock")


def service_environment(port):
    env = {
        "PATH": faketree.BIN,
        "HOME": faketree.CONF,
        "COOLPILOT_PORT": str(port),
        "COOLPILOT_SOCKET": socket_path(port),
        "COOLPILOT_TOKEN": TOKEN,
        "COOLPILOT_SYSFS_ROOT": faketree.ROOT,
        "COOLPILOT_CONFIG_DIR": faketree.CONF,
        "COOLPILOT_DATA_DIR": faketree.DATA,
        "COOLPILOT_DIAG_DIR": faketree.DIAG,
        "COOLPILOT_RUN_USER": faketree.RUN_USER,
        "COOLPILOT_SESSION_HOME": faketree.SESSION_HOME,
        "DOCKER_HOST": "unix://" + os.path.join(faketree.RUN_USER, "no-docker.sock"),   # Docker is not there unless a test puts it there
        "COOLPILOT_DIST": os.path.join(faketree.ROOT, "dist"),
        "COOLPILOT_BLACKBOX_INTERVAL": os.environ.get("COOLPILOT_BLACKBOX_INTERVAL", "3600"),
        "COOLPILOT_CHARGE_CHECK_INTERVAL": "0.2",
        "COOLPILOT_DISPLAY_WATCH_INTERVAL": "3600",   # test_monitors_plug.py looks at it often; nobody else wants the arrangement changed under them
    }
    if "PYTHONPATH" in os.environ:
        env["PYTHONPATH"] = os.environ["PYTHONPATH"]
    return env


class Running:
    """A started service: `client` talks to it, `kill()` ends it the hard way (no clean shutdown), `stop()` the normal way."""
    def __init__(self, overrides=None, tools=False):
        self.port = free_port()
        env = service_environment(self.port)
        env.update(overrides or {})
        self.log = open(os.path.join(faketree.SERVICE_LOGS, f"service-{self.port}.log"), "w")
        self.proc = subprocess.Popen(tools_command(env["COOLPILOT_SOCKET"]) if tools and SOCKET_MODE else service_command(), env=env, cwd=BACKEND, stdout=self.log, stderr=subprocess.STDOUT)
        self.client = SocketClient(env["COOLPILOT_SOCKET"], self.port) if SOCKET_MODE else Client(self.port)
        deadline = time.time() + 20
        while time.time() < deadline:
            if self.proc.poll() is not None:
                pytest.fail("the service stopped at start: " + open(self.log.name).read()[-800:])
            try:
                self.client.get("/api/settings")
                return
            except (OSError, ValueError):
                time.sleep(0.1)
        self.proc.kill()
        pytest.fail("the service did not answer within 20 s")

    def stop(self):
        self.proc.terminate()
        try:
            self.proc.wait(10)
        except subprocess.TimeoutExpired:
            self.proc.kill()

    def kill(self):
        self.proc.kill()
        self.proc.wait(10)


@pytest.fixture(scope="module")
def service(request):
    """One service for each test file, on a free port, on the fake machine. A file can set SERVICE_ENV = {...} to change its environment."""
    faketree.reset()
    running = Running(getattr(request.module, "SERVICE_ENV", None), tools=getattr(request.module, "USES_TOOLS", False))
    running.client.running = running
    yield running.client
    running.stop()


@pytest.fixture
def start_service(request):
    """Starts another service (for a restart, or after a kill); stopped at the end of the test."""
    started = []

    def start(overrides=None):
        r = Running(overrides, tools=getattr(request.module, "USES_TOOLS", False))
        started.append(r)
        return r
    yield start
    for r in started:
        r.stop()


@pytest.fixture(autouse=True)
def fresh_machine(service):
    faketree.reset()
    yield


@pytest.fixture
def client(service):
    return service


@pytest.fixture
def apply_boot(service):
    """Runs the program the boot and resume units run (`reapply=True`: after sleep or a charger change). Returns its output.
    Its output is kept with the service logs, and it must end with 0 or 1: anything else (a crash, a sanitizer report) fails the test."""
    counter = []

    def run(reapply=False, env=None):
        r = subprocess.run(apply_command() + (["--reapply"] if reapply else []), env={**service_environment(service.port), **(env or {})}, cwd=BACKEND,
                           capture_output=True, text=True, timeout=30)
        counter.append(1)
        with open(os.path.join(faketree.SERVICE_LOGS, f"apply-{service.port}-{len(counter)}.log"), "w") as f:
            f.write(r.stdout + r.stderr)
        assert r.returncode in (0, 1), f"the apply program ended with {r.returncode}: {r.stderr[-1500:]}"
        return r
    return run


def pytest_collection_modifyitems(config, items):
    """On the socket (the C++ service) only the tests in socket_allowlist.txt run; it grows with each phase. Never edit a test to make it pass here."""
    if not SOCKET_MODE:
        return
    with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "socket_allowlist.txt")) as f:
        allowed = [ln.split("#")[0].strip() for ln in f]
    allowed = [a for a in allowed if a]
    keep, drop = [], []
    for item in items:
        file, _, name = item.nodeid.partition("::")
        file = os.path.basename(file)
        ok = any(a == file or a == f"{file}::{name}" for a in allowed)
        (keep if ok else drop).append(item)
    items[:] = keep
    config.hook.pytest_deselected(items=drop)


def pytest_sessionfinish(session, exitstatus):
    """When something failed, show what the services printed (a crash or a sanitizer report is only there)."""
    if exitstatus == 0:
        return
    for name in sorted(os.listdir(faketree.SERVICE_LOGS)):
        with open(os.path.join(faketree.SERVICE_LOGS, name), errors="replace") as f:
            tail = f.read()[-1500:]
        if tail.strip():
            print(f"\n--- {name} (the end) ---\n{tail}")
