"""The crash tests (~/crashdiag/crashdiag.sh) run from the window: start, mark where the laptop is touched, stop, read the logs.

The script is faked: it prints what it was asked, answers a mark with a MARK line, and on Ctrl+C writes "survived" to results.txt, as the real one does."""
import os
import pwd
import time

import faketree
from faketree import BIN, DIAG

SCRIPT = """#!/bin/bash
if [ "$1" = report ]; then echo "REPORT for $HOME"; echo "a warning" >&2; exit 0; fi
echo "started $2 $3 in $PWD"
trap 'echo stopped; echo "survived $2 $(date)" >> results.txt; exit 0' INT TERM
while true; do
  if read -rsn1 -t 0.1 k; then echo "MARK $k"; fi
done
"""


def install_script():
    """The script, and what the service needs on its PATH to run it: `env` (to set the user's environment) and `bash` (for the report)."""
    with open(os.path.join(DIAG, "crashdiag.sh"), "w") as f:
        f.write(SCRIPT)
    for tool in ("env", "bash"):
        for d in ("/usr/bin", "/bin"):
            if os.path.exists(os.path.join(d, tool)):
                os.symlink(os.path.join(d, tool), os.path.join(BIN, tool))
                break


def wait_output(client, text, seconds=8):
    deadline = time.time() + seconds
    while time.time() < deadline:
        out = client.get("/api/diag").get_json()["output"]
        if any(text in line for line in out):
            return out
        time.sleep(0.1)
    raise AssertionError((text, client.get("/api/diag").get_json()))


def test_without_the_script_nothing_can_run(client):
    s = client.get("/api/diag").get_json()
    assert s["available"] is False and s["running"] is False and s["output"] == []
    assert s["tests"] == ["idle", "cpu", "ram", "gpu", "disk", "all"] and s["areas"]["5"] == "touchpad" and s["areas"]["0"] == "not-touching"
    assert s["test"] is None and s["minutes"] is None and s["started"] is None
    for r in (client.post("/api/diag/start", json={"test": "cpu", "minutes": 5}), client.get("/api/diag/report")):
        assert r.status_code == 400 and "not found" in r.get_json()["error"]
    assert client.get("/api/diag/logs").get_json() == {"logs": [], "results": []}


def test_a_crash_test_runs_takes_marks_and_stops(client):
    install_script()
    assert client.get("/api/diag").get_json()["available"] is True
    for bad in ({"test": "nope", "minutes": 5}, {"test": "cpu", "minutes": 0}, {"test": "cpu", "minutes": 121}, {"test": "cpu", "minutes": "x"}):
        assert client.post("/api/diag/start", json=bad).status_code == 400, bad
    assert client.post("/api/diag/mark", json={"area": "5"}).get_json() == {"error": "no test running"}
    started = client.post("/api/diag/start", json={"test": "cpu", "minutes": 5}).get_json()
    assert started["running"] is True and started["test"] == "cpu" and started["minutes"] == 5
    assert abs(started["started"] - time.time()) < 60
    out = wait_output(client, "started cpu 5")
    assert out[0] == f"started cpu 5 in {DIAG}"
    again = client.post("/api/diag/start", json={"test": "idle", "minutes": 5})
    assert again.status_code == 400 and again.get_json()["error"] == "a test is already running"
    assert client.post("/api/diag/mark", json={"area": "x"}).get_json() == {"error": "unknown area"}
    assert client.post("/api/diag/mark", json={"area": "5"}).get_json() == {"ok": True, "area": "touchpad"}
    wait_output(client, "MARK 5")
    done = client.post("/api/diag/stop").get_json()
    assert done["running"] is False and done["test"] == "cpu" and "stopped" in done["output"]
    results = client.get("/api/diag/logs").get_json()["results"]
    assert len(results) == 1 and results[0].startswith("survived cpu ")
    assert client.post("/api/diag/stop").get_json()["running"] is False          # nothing to stop: just the status
    assert client.post("/api/diag/mark", json={"area": "5"}).status_code == 400


def test_the_logs_of_earlier_tests(client):
    logs = os.path.join(DIAG, "logs")
    os.makedirs(logs)
    with open(os.path.join(logs, "20250102-030405-cpu.log"), "w") as f:
        f.write("cpu test, 10 minutes\n03:04:06.1 tick\n03:04:07.2 >>> MARK 5 touchpad\n03:04:08.3 tick\n")
    with open(os.path.join(logs, "20250102-030405-cpu.kernel.log"), "w") as f:
        f.write("".join(f"kernel line {i}\n" for i in range(80)))
    with open(os.path.join(logs, "20250101-101010-idle.log"), "w") as f:
        f.write("idle test\n")
    for ignored in ("notes.txt", "2025-01-01.log", "20250101-101010-IDLE.log"):
        open(os.path.join(logs, ignored), "w").close()
    with open(os.path.join(DIAG, "results.txt"), "w") as f:
        f.write("survived idle Wed\nsurvived cpu Thu\n")
    d = client.get("/api/diag/logs").get_json()
    assert d["results"] == ["survived idle Wed", "survived cpu Thu"]
    assert d["logs"] == [{"name": "20250102-030405-cpu.log", "test": "cpu", "lines": 4, "marks": 1, "first": "03:04:06.1", "last": "03:04:08.3"},
                         {"name": "20250101-101010-idle.log", "test": "idle", "lines": 1, "marks": 0, "first": None, "last": None}]
    one = client.get("/api/diag/logs/20250102-030405-cpu.log").get_json()
    assert one["name"] == "20250102-030405-cpu.log" and one["header"] == ["cpu test, 10 minutes"]
    assert one["lines"] == ["03:04:06.1 tick", "03:04:07.2 >>> MARK 5 touchpad", "03:04:08.3 tick"]
    assert one["kernel"] == [f"kernel line {i}" for i in range(30, 80)]
    short = client.get("/api/diag/logs/20250102-030405-cpu.kernel.log")
    assert short.status_code == 200 and short.get_json()["kernel"] == [] and short.get_json()["header"] == ["kernel line 0"]   # a kernel log has none of its own
    assert client.get("/api/diag/logs/20250102-030405-ram.log").get_json() == {"error": "no such log"}
    assert client.get("/api/diag/logs/notes.txt").get_json() == {"error": "bad log name"}
    assert client.get("/api/diag/logs/notes.txt").status_code == 404


def test_the_service_report(client):
    install_script()
    r = client.get("/api/diag/report").get_json()
    assert r == {"report": f"REPORT for {pwd.getpwuid(os.getuid()).pw_dir}\na warning\n"}
