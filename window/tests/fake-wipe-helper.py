#!/usr/bin/env python3
"""A stand-in for coolpilot-wipe, for smoke.py: `worker` speaks the helper's JSON lines. Once started it says what FAKE_WIPE_MODE asks for
(a finished look into a disk image, or a wipe in progress), and answers every question with an empty list. It never touches a file."""
import json
import os
import sys
import time


def say(**event):
    print(json.dumps(event), flush=True)


if sys.argv[1:] != ["worker"]:
    sys.exit(2)
mode = os.environ.get("FAKE_WIPE_MODE", "")
say(event="hello", version=1, home="/home/me", systemReserve=0)
if mode == "find":
    say(event="finding", path="/x.img")
    say(event="found", path="/x.img", result={"total": 2, "truncated": False, "error": "", "recoverable": 1, "partly": 0, "wiped": 1, "unreadable": 0, "unknown": 0,
        "files": [{"name": "/Documents/a.pdf", "size": 2400000, "state": "recoverable"}, {"name": "/b.txt", "size": 9, "state": "wiped"}]})
if mode == "wiping":
    say(event="added", id=1, path="/home/me/a.pdf")
    say(event="scanned", id=1, item={"id": 1, "path": "/home/me/a.pdf", "verdict": "wiped", "label": "Wiped", "detail": "Overwritten in place.", "type": "file",
        "bytes": 5000, "files": 1, "blocked": False})
    say(event="state", state="wiping", job="files")
    say(event="progress", path="/home/me/a.pdf", bytesDone=2000, bytesTotal=5000, filesDone=0, filesTotal=1)
for line in sys.stdin:
    command = json.loads(line)
    if "req" in command:
        say(event={"trash": "trash", "leftovers": "leftovers", "drives": "drives", "removeLeftovers": "leftovers", "browse": "browse"}.get(command["cmd"], "ok"),
            items=[], drives=[], truncated=False, entries=[], path="/", req=command["req"])
