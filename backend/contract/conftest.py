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


def service_environment(port):
    env = {
        "PATH": faketree.BIN,
        "HOME": faketree.CONF,
        "COOLPILOT_PORT": str(port),
        "COOLPILOT_TOKEN": TOKEN,
        "COOLPILOT_SYSFS_ROOT": faketree.ROOT,
        "COOLPILOT_CONFIG_DIR": faketree.CONF,
        "COOLPILOT_DATA_DIR": faketree.DATA,
        "COOLPILOT_DIAG_DIR": faketree.DIAG,
        "COOLPILOT_RUN_USER": faketree.RUN_USER,
        "COOLPILOT_DIST": os.path.join(faketree.ROOT, "dist"),
        "COOLPILOT_BLACKBOX_INTERVAL": os.environ.get("COOLPILOT_BLACKBOX_INTERVAL", "3600"),
        "COOLPILOT_CHARGE_CHECK_INTERVAL": "0.2",
    }
    if "PYTHONPATH" in os.environ:
        env["PYTHONPATH"] = os.environ["PYTHONPATH"]
    return env


@pytest.fixture(scope="module")
def service():
    """One service for each test file, on a free port, on the fake machine."""
    faketree.reset()
    port = free_port()
    log = open(os.path.join(faketree.LOGS, "service.log"), "w")
    proc = subprocess.Popen(service_command(), env=service_environment(port), cwd=BACKEND, stdout=log, stderr=subprocess.STDOUT)
    client = Client(port)
    deadline = time.time() + 20
    while time.time() < deadline:
        if proc.poll() is not None:
            pytest.fail("the service stopped at start: " + open(log.name).read()[-800:])
        try:
            client.get("/api/settings")
            break
        except OSError:
            time.sleep(0.1)
    else:
        proc.kill()
        pytest.fail("the service did not answer within 20 s")
    yield client
    proc.terminate()
    try:
        proc.wait(10)
    except subprocess.TimeoutExpired:
        proc.kill()


@pytest.fixture(autouse=True)
def fresh_machine(service):
    faketree.reset()
    yield


@pytest.fixture
def client(service):
    return service


@pytest.fixture
def apply_boot(service):
    """Runs the program the boot and resume units run (`reapply=True`: after sleep or a charger change). Returns its output."""
    def run(reapply=False):
        r = subprocess.run(apply_command() + (["--reapply"] if reapply else []), env=service_environment(service.port), cwd=BACKEND,
                           capture_output=True, text=True, timeout=30)
        return r
    return run
