"""Who may talk to the service on its socket, and what it does with a bad line. Only the socket service has this (the Python one has the token)."""
import json
import os
import socket

import pytest

from conftest import SOCKET_MODE

pytestmark = pytest.mark.skipif(not SOCKET_MODE, reason="socket only")


def _raw(client, payload: bytes):
    with socket.socket(socket.AF_UNIX) as s:
        s.settimeout(10)
        s.connect(client.path)
        s.sendall(payload)
        buf = b""
        while not buf.endswith(b"\n"):
            chunk = s.recv(65536)
            if not chunk:
                break
            buf += chunk
    return json.loads(buf)


def test_the_user_it_was_installed_for_may_ask(client):
    assert client.get("/api/settings").status_code == 200


def test_anyone_can_connect_but_only_the_right_user_is_answered(client):
    """The socket file is open to all (a user who may not ask still gets a clear 403); who is answered is decided by the caller's user id."""
    assert os.stat(client.path).st_mode & 0o006 == 0o006


def test_a_line_that_is_not_json_is_a_400(client):
    a = _raw(client, b"{broken\n")
    assert a["status"] == 400 and a["body"]["error"]
    assert _raw(client, b"[1, 2]\n")["status"] == 400
    assert _raw(client, b'{"method": "GET"}\n')["status"] == 400


def test_a_huge_line_is_refused(client):
    a = _raw(client, b'{"method": "GET", "path": "/api/' + b"a" * (2 * 1024 * 1024) + b'"}\n')
    assert a["status"] == 413
    assert client.get("/api/settings").status_code == 200       # and the service is still there


def test_one_connection_can_ask_more_than_once(client):
    with socket.socket(socket.AF_UNIX) as s:
        s.settimeout(10)
        s.connect(client.path)
        f = s.makefile("rwb")
        for _ in range(3):
            f.write(b'{"method": "GET", "path": "/api/keyboard"}\n')
            f.flush()
            assert json.loads(f.readline())["status"] == 200


@pytest.mark.skipif(os.geteuid() == 0, reason="root is always allowed")
def test_somebody_else_is_refused(start_service):
    other = start_service({"COOLPILOT_USER": "nobody"})
    r = other.client.get("/api/settings")
    assert r.status_code == 403 and r.get_json()["error"]
