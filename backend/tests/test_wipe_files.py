"""Wipe files page. Real helper, real files, but only in temporary folders."""
import os
import time

import pytest

from coolpilot import wipe_files

HELPER = wipe_files.find_helper()
needs_helper = pytest.mark.skipif(not HELPER, reason="coolpilot-wipe isn't built (cmake -S wipe -B wipe/build)")


@pytest.fixture
def svc(monkeypatch):
    if HELPER:
        monkeypatch.setenv("COOLPILOT_WIPE_HELPER", HELPER)
    s = wipe_files.WipeService()
    monkeypatch.setattr(wipe_files, "service", s)
    yield s
    s.shutdown()


def until(fn, seconds=10):
    end = time.time() + seconds
    while time.time() < end:
        v = fn()
        if v:
            return v
        time.sleep(0.05)
    raise AssertionError("timed out")


def test_paths_must_be_absolute_and_listed(svc):
    for bad in (None, [], "x", ["relative"], [5], ["/a\0b"], ["/x"] * 501):
        with pytest.raises(wipe_files.WipeError):
            wipe_files._clean_paths(bad)


def test_routes_refuse_bad_input(client, svc):
    assert client.post("/api/wipe-files/add", json={"paths": ["relative"]}).status_code == 400
    assert client.post("/api/wipe-files/remove", json={"id": "1"}).status_code == 400
    assert client.post("/api/wipe-files/wipe", json={"clear_read_only": "yes"}).status_code == 400
    assert client.post("/api/wipe-files/space", json={"folder": "nope"}).status_code == 400
    assert client.get("/api/wipe-files/browse?path=relative").status_code == 400
    assert client.post("/api/wipe-files/add", json={"paths": ["/x"]},
                       headers={"X-CoolPilot-Token": ""}).status_code in (401, 403)


def test_not_installed(client, monkeypatch, svc):
    monkeypatch.setenv("COOLPILOT_WIPE_HELPER", "/nonexistent/coolpilot-wipe")
    status = client.get("/api/wipe-files").get_json()
    assert status["available"] is False
    r = client.post("/api/wipe-files/add", json={"paths": ["/tmp/x"]})
    assert r.status_code == 400 and "isn't installed" in r.get_json()["error"]


@needs_helper
def test_review_then_wipe(client, svc, tmp_path):
    keep = tmp_path / "keep.txt"
    keep.write_text("stay")
    secret = tmp_path / "secret.txt"
    secret.write_text("x" * 5000)
    folder = tmp_path / "folder"
    folder.mkdir()
    (folder / ".hidden").write_text("h")

    r = client.post("/api/wipe-files/add", json={"paths": [str(secret), str(folder)]})
    assert r.status_code == 200
    st = until(lambda: (s := client.get("/api/wipe-files").get_json())["ready"] and s)
    assert {i["path"] for i in st["items"]} == {str(secret), str(folder)}
    assert all(i["verdict"] in ("wiped", "cleaned", "deleted") for i in st["items"])
    assert next(i for i in st["items"] if i["path"] == str(folder))["hidden"] == 1
    assert secret.exists()  # reviewing changes nothing

    # a second add of the same file says so
    client.post("/api/wipe-files/add", json={"paths": [str(secret)]})
    until(lambda: client.get("/api/wipe-files").get_json()["notice"])

    assert client.post("/api/wipe-files/wipe", json={}).status_code == 200
    st = until(lambda: (s := client.get("/api/wipe-files").get_json())["state"] == "done" and s)
    assert st["job"] == "files"
    assert not secret.exists() and not folder.exists()
    assert keep.read_text() == "stay"
    assert all(r["complete"] for r in st["results"])

    # a new add starts a new list
    client.post("/api/wipe-files/add", json={"paths": [str(keep)]})
    st = until(lambda: (s := client.get("/api/wipe-files").get_json())["items"] and s)
    assert st["state"] == "review" and len(st["items"]) == 1 and not st["results"]
    assert client.post("/api/wipe-files/clear").status_code == 200


@needs_helper
def test_the_system_is_never_wiped(client, svc):
    client.post("/api/wipe-files/add", json={"paths": ["/usr", "/etc/passwd", os.path.expanduser("~")]})
    st = until(lambda: (s := client.get("/api/wipe-files").get_json())["items"] and not s["scanning"] and s)
    assert len(st["items"]) == 3 and all(i["blocked"] for i in st["items"])
    assert st["ready"] is False
    assert client.post("/api/wipe-files/wipe", json={}).status_code == 400
    assert os.path.exists("/etc/passwd")


@needs_helper
def test_browse_lists_a_folder(client, svc, tmp_path):
    (tmp_path / "b.txt").write_text("1")
    (tmp_path / "a").mkdir()
    r = client.get(f"/api/wipe-files/browse?path={tmp_path}").get_json()
    assert [(e["name"], e["type"]) for e in r["entries"]] == [("a", "folder"), ("b.txt", "file")]
    assert r["path"] == str(tmp_path)
    assert client.get(f"/api/wipe-files/browse?path={tmp_path}/b.txt").status_code == 400


@needs_helper
def test_free_space_only_on_listed_drives(client, svc):
    # an arbitrary folder is never a drive folder
    r = client.post("/api/wipe-files/space", json={"folder": "/etc"})
    assert r.status_code == 200  # accepted for asking; the helper refuses it
    time.sleep(0.5)
    st = client.get("/api/wipe-files").get_json()
    assert st["state"] != "wiping"
    assert st["error"] == "no such drive"


@needs_helper
def test_the_helper_starts_when_asked(svc, tmp_path):
    svc.add([str(tmp_path)])
    until(lambda: svc._proc is not None)
    assert svc._proc.poll() is None
