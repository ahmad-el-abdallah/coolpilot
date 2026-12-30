"""Recovering deleted files (the other half of the Wipe & recover page): what the page may ask of the helper (coolpilot-recover), and one
disk image from opening to the restored files. No drive is ever listed or opened here: the helper gets no message bus.

The window answers these routes itself (window/src/tools/recover.cpp), as the user, and coolpilot-tools serves them to these tests.
The helper is recover/build/coolpilot-recover, or COOLPILOT_CONTRACT_RECOVER_HELPER. Its own tests are in recover/tests."""
import os
import random
import struct
import time
import zlib

import pytest

import faketree
from conftest import ROOT

HELPER = os.environ.get("COOLPILOT_CONTRACT_RECOVER_HELPER") or os.path.join(ROOT, "recover", "build", "coolpilot-recover")
needs_helper = pytest.mark.skipif(not os.access(HELPER, os.X_OK), reason="coolpilot-recover isn't built (cmake -S recover -B recover/build)")
needs_fuse = pytest.mark.skipif(not os.access("/dev/fuse", os.R_OK | os.W_OK), reason="no FUSE here")

USES_TOOLS = True
SERVICE_ENV = {"COOLPILOT_RECOVER_HELPER": HELPER, "XDG_CACHE_HOME": os.path.join(faketree.CONF, "cache"), "XDG_RUNTIME_DIR": faketree.RUN_USER,
               "DBUS_SYSTEM_BUS_ADDRESS": "unix:path=/nonexistent"}


def status(client):
    r = client.get("/api/recover")
    assert r.status_code == 200
    return r.get_json()


def settled(client):
    """The state once the helper has nothing more to do"""
    end = time.time() + 30
    while time.time() < end:
        st = status(client)
        if st["state"] in ("idle", "open"):
            return st
        time.sleep(0.05)
    raise AssertionError("timed out")


def error(r):
    assert r.status_code == 400, r.get_json()
    return r.get_json()["error"]


def png(noise):
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 100, 100, 8, 0, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(b"".join(b"\0" + noise.randbytes(100) for _ in range(100)))) + chunk(b"IEND", b""))


def fat_image(files):
    """A small FAT16 drive whose files were deleted the way every system does it: the first letter of the name is gone, the contents stay."""
    boot = b"\xeb\x3c\x90MSDOS5.0" + struct.pack("<HBHBHHBHHHII", 512, 4, 1, 1, 512, 32065, 0xF8, 32, 0, 0, 0, 0)
    disk = bytearray(32065 * 512)
    disk[:len(boot)] = boot
    disk[36:62] = b"\x80\0\x29" + b"1234" + b"NO NAME    " + b"FAT16   "
    disk[510:512] = b"\x55\xaa"
    disk[512:516] = b"\xf8\xff\xff\xff"
    root, data = 33 * 512, 65 * 512
    for i, (name, contents) in enumerate(files):
        cluster = 100 * (i + 1)
        disk[root + i * 32:root + i * 32 + 32] = b"\xe5" + name[1:] + b"\x20" + bytes(10) + struct.pack("<HHHI", 0, 0x5A21, cluster, len(contents))
        at = data + (cluster - 2) * 2048
        disk[at:at + len(contents)] = contents
    return bytes(disk)


@pytest.mark.parametrize("path,body,message", [
    ("open", {}, "drive or image is needed"), ("open", {"drive": 5}, "drive or image is needed"), ("open", {"image": "old.img"}, "image must be a full path"),
    ("copy", {}, "folder must be a full path"), ("copy", {"folder": "copies"}, "folder must be a full path"), ("copy", {"folder": "/a\0b"}, "folder must be a full path"),
    ("scan", {}, "deep must be true or false"), ("scan", {"deep": "yes"}, "deep must be true or false"),
    ("restore", {"ids": [1]}, "folder must be a full path"), ("restore", {"folder": "/tmp"}, "ids or state is needed"),
    ("restore", {"folder": "/tmp", "ids": "all"}, "ids or state is needed")])
def test_bad_input_is_refused(client, path, body, message):
    assert error(client.post("/api/recover/" + path, json=body)) == message


def test_there_is_nothing_else(client):
    assert client.get("/api/recover/nope").status_code == 404
    assert client.get("/api/recover/results/1").status_code == 404
    assert client.get("/api/recover/scan").status_code == 405
    assert client.post("/api/recover/drives").status_code == 405
    assert client.delete("/api/recover/close").status_code == 405


def test_not_installed(start_service):
    other = start_service({**SERVICE_ENV, "COOLPILOT_RECOVER_HELPER": "/nonexistent/coolpilot-recover"})
    assert status(other.client)["available"] is False
    assert error(other.client.get("/api/recover/drives")) == "The recovery helper (coolpilot-recover) isn't installed"


@needs_helper
def test_the_status_with_nothing_open(client):
    st = status(client)
    assert st["available"] is True and st["state"] == "idle" and st["drive"] == {} and st["counts"]["total"] == 0 and st["error"] == "" and st["restored"] == {}
    assert {"copy", "volumes", "notes", "scanned", "badReads", "stopping"} <= set(st)


@needs_helper
def test_the_helper_says_why_not(client):
    assert error(client.get("/api/recover/drives")) == "The system's message bus can't be reached, and drives are opened through it."
    assert error(client.post("/api/recover/scan", json={"deep": False})) == "Open a drive first"
    assert error(client.post("/api/recover/open", json={"image": "/dev/null"})) == "That isn't a disk image that can be read"
    assert isinstance(client.get("/api/recover/places").get_json()["places"], list)


@needs_helper
@needs_fuse
def test_from_an_image_to_the_files(client, tmp_path):
    noise = random.Random(1)
    beach, notes = png(noise), b"Buy milk. " * 100
    image = tmp_path / "old drive.img"
    image.write_bytes(fat_image([(b"BEACH   PNG", beach), (b"NOTES   TXT", notes)]))
    before = image.read_bytes()
    out = tmp_path / "out"
    out.mkdir()

    assert client.post("/api/recover/open", json={"image": str(image)}).status_code == 200
    st = settled(client)
    assert st["state"] == "open" and st["drive"]["name"] == "old drive.img" and st["drive"]["size"] == len(before)
    assert client.post("/api/recover/scan", json={"deep": False}).status_code == 200
    st = settled(client)
    assert st["scanned"] == "quick" and st["counts"] == {"total": 2, "full": False, "kinds": {"photo": 1, "document": 1}, "states": {"good": 1, "unknown": 1}}

    page = client.get("/api/recover/results?kind=photo&count=10").get_json()
    assert page["total"] == 1 and page["bytes"] == len(beach)
    photo = page["items"][0]
    assert set(photo) == {"id", "name", "folder", "size", "time", "state", "kind", "named"} and photo["name"].lower().endswith("each.png") and photo["state"] == "good"
    assert client.get("/api/recover/results?text=OTES&count=10").get_json()["total"] == 1
    assert client.get("/api/recover/results?from=1&count=1").get_json()["total"] == 2

    assert client.post("/api/recover/restore", json={"folder": str(out), "ids": [photo["id"]]}).status_code == 200
    done = settled(client)["restored"]
    assert (done["verified"], done["restored"], done["damaged"], done["failed"]) == (1, 0, 0, 0)
    assert [f.read_bytes() for f in out.rglob("*") if f.suffix.lower() == ".png"] == [beach]
    assert client.post("/api/recover/restore", json={"folder": str(out), "state": "usable", "kind": "document"}).status_code == 200
    done = settled(client)["restored"]
    assert (done["verified"], done["restored"], done["damaged"], done["failed"]) == (0, 1, 0, 0), done

    assert client.post("/api/recover/close").status_code == 200
    assert settled(client)["state"] == "idle"
    assert image.read_bytes() == before                              # not one byte of it changed
