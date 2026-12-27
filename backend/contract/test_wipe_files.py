"""The Wipe files page: the list a wipe works on, what the helper (coolpilot-wipe) says, and what is never wiped. Real helper, real files, only in temporary folders.

Like Vibe and Omo Agent (test_vibe_app.py), the Python service answers these routes as root's helper; after the switch the window answers them itself
(window/src/tools/wipe.cpp), as the user, and coolpilot-tools serves them to these tests. Both start the same helper: wipe/build/coolpilot-wipe, or
COOLPILOT_CONTRACT_WIPE_HELPER."""
import os
import time
import urllib.parse

import pytest

import faketree
from conftest import BACKEND
from faketree import SESSION_HOME

_BUILT = os.path.normpath(os.path.join(BACKEND, "..", "wipe", "build", "coolpilot-wipe"))
HELPER = os.environ.get("COOLPILOT_CONTRACT_WIPE_HELPER") or _BUILT
needs_helper = pytest.mark.skipif(not os.access(HELPER, os.X_OK), reason="coolpilot-wipe isn't built (cmake -S wipe -B wipe/build)")

USES_TOOLS = True
SERVICE_ENV = {"COOLPILOT_WIPE_HELPER": HELPER, "COOLPILOT_WIPE_HOME": SESSION_HOME, "COOLPILOT_WIPE_TRASH_TOPS": ""}   # no drives: the real ones are never read
WORK = os.path.join(faketree.LOGS, "..")   # the files a test wipes live in a folder of their own, below


def until(fn, seconds=15):
    end = time.time() + seconds
    while time.time() < end:
        v = fn()
        if v:
            return v
        time.sleep(0.05)
    raise AssertionError("timed out")


def status(client):
    r = client.get("/api/wipe-files")
    assert r.status_code == 200
    return r.get_json()


def error(r):
    assert r.status_code == 400, r.get_json()
    return r.get_json()["error"]


@pytest.fixture(autouse=True)
def empty_list(client):
    """The helper lives as long as the service: every test starts from an empty list."""
    if os.access(HELPER, os.X_OK):
        client.post("/api/wipe-files/clear")
        until(lambda: status(client)["items"] == [] and status(client)["state"] == "review")
    yield


@pytest.fixture
def work(tmp_path):
    return tmp_path


@pytest.mark.parametrize("bad,message", [(None, "paths must be a list of file or folder paths"), ([], "paths must be a list of file or folder paths"),
                                         ("x", "paths must be a list of file or folder paths"), (["relative"], "every path must be an absolute path"),
                                         ([5], "every path must be an absolute path"), (["/a\0b"], "every path must be an absolute path"),
                                         (["/x"] * 501, "at most 500 items at a time"), (["/" + "a" * 4100], "every path must be an absolute path")])
def test_paths_must_be_absolute_and_listed(client, bad, message):
    assert error(client.post("/api/wipe-files/add", json={"paths": bad})) == message


def test_the_other_calls_refuse_bad_input(client):
    assert error(client.post("/api/wipe-files/remove", json={"id": "1"})) == "id must be a number"
    assert error(client.post("/api/wipe-files/remove", json={"id": True})) == "id must be a number"
    assert error(client.post("/api/wipe-files/wipe", json={"clear_read_only": "yes"})) == "clear_read_only must be true or false"
    assert error(client.post("/api/wipe-files/space", json={"folder": "nope"})) == "folder must be one of the drives' folders"
    assert error(client.post("/api/wipe-files/space", json={})) == "folder must be one of the drives' folders"
    assert error(client.get("/api/wipe-files/browse?path=relative")) == "path must be an absolute path"
    assert error(client.post("/api/wipe-files/find", json={"path": "disk.img"})) == "path must be the full path of a disk image"
    assert error(client.post("/api/wipe-files/find", json={})) == "path must be the full path of a disk image"


def test_not_installed(start_service):
    other = start_service({**SERVICE_ENV, "COOLPILOT_WIPE_HELPER": "/nonexistent/coolpilot-wipe"})
    st = other.client.get("/api/wipe-files").get_json()
    assert st["available"] is False
    r = other.client.post("/api/wipe-files/add", json={"paths": ["/tmp/x"]})
    assert r.status_code == 400 and r.get_json()["error"] == "The wipe helper (coolpilot-wipe) isn't installed"


@needs_helper
def test_the_status_of_an_empty_list(client):
    st = status(client)
    assert st["available"] is True and st["state"] == "review" and st["job"] == "files" and st["items"] == [] and st["scanning"] == 0
    assert st["ready"] is False and st["notice"] is None and st["progress"] == {} and st["stopping"] is False
    assert st["results"] == [] and st["space"] is None and st["error"] is None and st["find"] is None
    assert set(st) == {"available", "user", "state", "job", "items", "scanning", "ready", "notice", "progress", "stopping", "results", "space", "error", "find"}


@needs_helper
def test_review_then_wipe(client, work):
    keep = work / "keep.txt"
    keep.write_text("stay")
    secret = work / "secret.txt"
    secret.write_text("x" * 5000)
    folder = work / "folder"
    folder.mkdir()
    (folder / ".hidden").write_text("h")

    assert client.post("/api/wipe-files/add", json={"paths": [str(secret), str(folder)]}).status_code == 200
    st = until(lambda: (s := status(client))["ready"] and s)
    assert {i["path"] for i in st["items"]} == {str(secret), str(folder)}
    assert all(i["verdict"] in ("wiped", "cleaned", "deleted") for i in st["items"])
    assert next(i for i in st["items"] if i["path"] == str(folder))["hidden"] == 1
    assert st["user"] and secret.exists()                          # reviewing changes nothing

    client.post("/api/wipe-files/add", json={"paths": [str(secret)]})   # a second add of the same file says so
    until(lambda: status(client)["notice"])
    assert status(client)["notice"]["kind"] == "already-listed"

    assert client.post("/api/wipe-files/wipe", json={}).status_code == 200
    st = until(lambda: (s := status(client))["state"] == "done" and s)
    assert st["job"] == "files" and st["progress"]["filesTotal"] >= 1 and st["progress"]["elapsed"] >= 0
    assert not secret.exists() and not folder.exists() and keep.read_text() == "stay"
    assert st["results"] and all(r["complete"] for r in st["results"])
    assert client.post("/api/wipe-files/remove", json={"id": 1}).status_code == 400            # the list can't change now
    assert client.post("/api/wipe-files/wipe", json={}).get_json()["error"] == "The list isn't ready to wipe"

    client.post("/api/wipe-files/add", json={"paths": [str(keep)]})                            # a new add starts a new list
    st = until(lambda: (s := status(client))["items"] and s)
    assert st["state"] == "review" and len(st["items"]) == 1 and not st["results"]
    assert client.post("/api/wipe-files/clear").status_code == 200
    until(lambda: status(client)["items"] == [])


@needs_helper
def test_an_item_can_be_taken_off_the_list(client, work):
    a, b = work / "a.txt", work / "b.txt"
    a.write_text("1")
    b.write_text("2")
    client.post("/api/wipe-files/add", json={"paths": [str(a), str(b)]})
    st = until(lambda: (s := status(client))["ready"] and s)
    first = next(i for i in st["items"] if i["path"] == str(a))
    assert client.post("/api/wipe-files/remove", json={"id": first["id"]}).status_code == 200
    st = until(lambda: len((s := status(client))["items"]) == 1 and s)
    assert st["items"][0]["path"] == str(b) and a.exists() and b.exists()


@needs_helper
def test_the_system_is_never_wiped(client):
    client.post("/api/wipe-files/add", json={"paths": ["/usr", "/etc/passwd", SESSION_HOME]})
    st = until(lambda: (s := status(client))["items"] and not s["scanning"] and len(s["items"]) == 3 and s)
    assert all(i["blocked"] for i in st["items"])
    assert st["ready"] is False
    assert client.post("/api/wipe-files/wipe", json={}).get_json()["error"] == "The list isn't ready to wipe"
    assert os.path.exists("/etc/passwd")


@needs_helper
def test_browse_lists_a_folder(client, work):
    (work / "b.txt").write_text("1")
    (work / "a").mkdir()
    r = client.get(f"/api/wipe-files/browse?path={work}").get_json()
    assert [(e["name"], e["type"]) for e in r["entries"]] == [("a", "folder"), ("b.txt", "file")]
    assert r["path"] == str(work)
    assert "event" not in r and "req" not in r
    assert client.get(f"/api/wipe-files/browse?path={work}/b.txt").status_code == 400


@needs_helper
def test_browse_takes_a_path_with_odd_characters(client, work):
    odd = work / "caf\u00e9 & b\u00fcro 100%"
    odd.mkdir()
    (odd / "x.txt").write_text("1")
    r = client.get("/api/wipe-files/browse?path=" + urllib.parse.quote(str(odd), safe="")).get_json()
    assert [e["name"] for e in r["entries"]] == ["x.txt"] and r["path"] == str(odd)


@needs_helper
def test_drives_and_leftovers_are_lists(client):
    assert isinstance(client.get("/api/wipe-files/drives").get_json()["drives"], list)
    assert client.get("/api/wipe-files/leftovers").get_json() == {"items": []}
    assert client.post("/api/wipe-files/leftovers/remove").get_json() == {"items": []}


@needs_helper
def test_free_space_only_on_listed_drives(client):
    r = client.post("/api/wipe-files/space", json={"folder": "/etc"})
    assert r.status_code == 200                                   # accepted for asking; the helper refuses it
    st = until(lambda: status(client)["error"] and status(client))
    assert st["state"] != "wiping" and st["error"] == "no such drive"


@needs_helper
def test_stop_with_nothing_running_is_fine(client):
    assert client.post("/api/wipe-files/stop").get_json() == {"ok": True}


@needs_helper
def test_trash_lists_and_wipes_with_its_record(client):
    trash = f"{SESSION_HOME}/.local/share/Trash"
    for name in ("secret.txt", "other.txt"):
        os.makedirs(f"{trash}/files", exist_ok=True)
        os.makedirs(f"{trash}/info", exist_ok=True)
        with open(f"{trash}/files/{name}", "w") as f:
            f.write("x" * 2000)
        with open(f"{trash}/info/{name}.trashinfo", "w") as f:
            f.write(f"[Trash Info]\nPath=/home/x/{name}\nDeletionDate=2026-12-01T10:00:00\n")
    body = client.get("/api/wipe-files/trash").get_json()
    assert body.get("truncated") is False, body
    assert not any("infoPath" in i for i in body["items"])         # the records' paths stay inside the helper
    mine = {i["name"]: i for i in body["items"]}
    assert set(mine) == {"secret.txt", "other.txt"}
    assert mine["secret.txt"]["origin"] == "/home/x/secret.txt" and mine["secret.txt"]["where"] == "home"

    client.post("/api/wipe-files/add", json={"paths": [mine["secret.txt"]["path"]]})
    until(lambda: status(client)["ready"])
    assert client.post("/api/wipe-files/wipe", json={}).status_code == 200
    st = until(lambda: (s := status(client))["state"] == "done" and s)
    assert st["results"][0]["record"] == "removed"
    assert not os.path.exists(f"{trash}/files/secret.txt") and not os.path.exists(f"{trash}/info/secret.txt.trashinfo")
    assert os.path.exists(f"{trash}/files/other.txt") and os.path.exists(f"{trash}/info/other.txt.trashinfo")


@needs_helper
def test_find_deleted_reports_in_status(client, work):
    note = work / "note.txt"
    note.write_text("just text")
    assert client.post("/api/wipe-files/find", json={"path": str(work / "missing.img")}).status_code == 200
    st = until(lambda: (s := status(client))["find"] and s["find"]["state"] == "done" and s)
    assert st["find"]["path"] == str(work / "missing.img") and st["find"]["error"] and st["find"]["files"] == []
    client.post("/api/wipe-files/find", json={"path": str(note)})
    st = until(lambda: (s := status(client))["find"]["path"] == str(note) and s["find"]["state"] == "done" and s)
    assert st["find"]["error"] and note.read_text() == "just text"
