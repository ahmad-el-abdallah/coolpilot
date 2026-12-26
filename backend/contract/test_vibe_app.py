"""Set up Vibe: what the page learns from the installer's files, which folders are accepted, and the uninstaller.

The Python service answers these routes as root's helper; after the switch the window answers them itself, as the user (window/src/tools/vibe.cpp), and
coolpilot-tools serves them to these tests on a socket (conftest.py, USES_TOOLS). Starting the setup or Vibe opens a terminal or an app in a real
desktop session, which the Python service would do on this laptop too: only the tests marked "tools only" start anything, and only the C++ side can do that
without touching the real desktop."""
import json
import os
import shlex
import subprocess
import time

import pytest

import faketree
from conftest import SOCKET_MODE
from faketree import BIN, SESSION_HOME, fake_script, fake_tool, tool_calls

USES_TOOLS = True
SERVICE_ENV = {"COOLPILOT_VIBE_HOME": SESSION_HOME, "WAYLAND_DISPLAY": "wayland-test", "COOLPILOT_WAYLAND_DISPLAY": "wayland-test"}
tools_only = pytest.mark.skipif(not SOCKET_MODE, reason="would open a terminal on the real desktop through the Python service")
H = SESSION_HOME
DATA = f"{H}/.local/share/vibe"
STALE_AFTER = 2 * 3600


@pytest.fixture(autouse=True)
def env_program():
    """The Python service runs the user's programs through `env`, and the fake machine's PATH is empty."""
    os.symlink("/usr/bin/env", os.path.join(BIN, "env"))


def put(path, text="", mode=0o644):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)
    os.chmod(path, mode)


def install(name="vibe", version="1.2.3"):
    app = f"{H}/.local/bin/{name}"
    put(app, f"#!/bin/sh\necho x >> '{H}/asked'\necho 'vibe {version}'\n", 0o755)
    put(f"{DATA}/installed", app + "\n")
    return app


def status(client):
    r = client.get("/api/vibe")
    assert r.status_code == 200
    return r.get_json()


def setup(client, **body):
    return client.post("/api/vibe/setup", json=body)


def test_status_of_a_bare_computer(client):
    st = status(client)
    assert st["setup"] == "idle" and st["folder"] == "~/Vibe" and st["app"] is None and st["account"] is None
    assert not (st["folder_exists"] or st["folder_icon"] or st["source"]) and st["log_tail"] == []
    assert set(st) == {"folder", "folder_exists", "folder_icon", "file_managers", "git", "gh", "account", "app", "source", "setup", "log_tail"}
    assert isinstance(st["git"], bool) and isinstance(st["gh"], bool) and isinstance(st["file_managers"], list)


def test_status_of_a_finished_setup(client):
    app = install()
    put(f"{H}/.local/bin/folio", "#!/bin/sh\n", 0o755)
    put(f"{DATA}/setup.status", "ok\n")
    put(f"{DATA}/install.log", "\n".join(f"line {i}" for i in range(100)) + "\n")
    put(f"{H}/.local/share/icons/hicolor/scalable/places/folder-vibe.svg")
    put(f"{H}/.config/vibe/config.json", json.dumps({"folder": "~/Code"}))
    os.makedirs(f"{H}/Code")
    os.makedirs(f"{H}/Documents/vibe")
    st = status(client)
    assert st["setup"] == "ok" and st["folder"] == "~/Code" and st["folder_exists"] and st["folder_icon"] and st["source"]
    assert st["file_managers"][0] == "Folio" and st["gh"] is True or st["gh"] is False
    assert st["app"] == {"command": "vibe", "version": "1.2.3", "bytes": os.path.getsize(app)}
    assert len(st["log_tail"]) == 40 and st["log_tail"][-1] == "line 99" and st["log_tail"][0] == "line 60"
    status(client)
    with open(f"{H}/asked") as f:
        assert f.read() == "x\n"        # the page polls: the version is asked once


def test_the_folder_comes_from_vibes_own_setting_only_when_it_is_text(client):
    put(f"{H}/.config/vibe/config.json", json.dumps({"folder": 7}))
    assert status(client)["folder"] == "~/Vibe"
    put(f"{H}/.config/vibe/config.json", "{broken")
    assert status(client)["folder"] == "~/Vibe"


def test_another_program_called_vibe_is_not_ours(client):
    put(f"{H}/.local/bin/vibe", "#!/bin/sh\necho mistral\n", 0o755)
    assert status(client)["app"] is None
    r = client.post("/api/vibe/open")
    assert r.status_code == 400 and "not installed" in r.get_json()["error"]
    install("vibe-app")
    assert status(client)["app"]["command"] == "vibe-app"


def test_only_the_account_name_reaches_the_page(client):
    put(f"{H}/.local/bin/gh", "#!/bin/sh\n[ \"$*\" = 'config get -h github.com user' ] && echo someone\n", 0o755)
    st = status(client)
    assert st["gh"] is True and st["account"] is None            # gh has no account yet
    put(f"{H}/.config/gh/hosts.yml", "github.com:\n    user: someone\n    oauth_token: gho_secret\n")
    st = status(client)
    assert st["account"] == "someone" and "gho_secret" not in json.dumps(st)


def test_unknown_or_stale_state_is_idle(client):
    path = f"{DATA}/setup.status"
    put(path, "something odd\n")
    assert status(client)["setup"] == "idle"
    put(path, "running\n")
    assert status(client)["setup"] == "running"
    old = time.time() - STALE_AFTER - 60
    os.utime(path, (old, old))
    assert status(client)["setup"] == "idle"


@pytest.mark.parametrize("bad", [None, 1, ["~/Vibe"], "", "  ", "~", "~/", "Vibe", "/", "/etc", "/tmp/x", "~root/x", "~/../x", "~/a/../../x",
                                 "~/a\nb", "~/a\0b", "~/" + "x" * 2000, "$HOME/Vibe"])
def test_other_folders_are_refused(client, bad):
    r = setup(client, folder=bad)
    assert r.status_code == 400 and r.get_json()["error"]
    assert status(client)["setup"] == "idle"


def test_a_home_with_a_similar_name_a_link_out_and_a_file_are_refused(client, tmp_path):
    os.makedirs(H, exist_ok=True)
    os.symlink(tmp_path, f"{H}/out")
    put(f"{H}/file")
    for bad in (f"{H}2/Vibe", "~/out/Vibe", "~/file"):
        r = setup(client, folder=bad)
        assert r.status_code == 400, bad
    assert "is a file, not a folder" in setup(client, folder="~/file").get_json()["error"]
    assert status(client)["setup"] == "idle"


def test_the_two_switches_must_be_true_or_false(client):
    for bad in ({"folder_icon": "yes"}, {"source": 1}, {"folder_icon": None}):
        r = setup(client, **bad)
        assert r.status_code == 400 and r.get_json()["error"] == "folder_icon and source must be true or false"


def test_setup_refuses_while_one_is_running(client):
    put(f"{DATA}/setup.status", "running\n")
    r = setup(client, folder="~/Vibe")
    assert r.status_code == 400 and "already running" in r.get_json()["error"]


def test_remove_runs_vibes_own_uninstaller(client):
    r = client.post("/api/vibe/remove")
    assert r.status_code == 400 and r.get_json()["error"] == "Vibe is not installed"
    app = install()
    put(f"{H}/Vibe/project/file", "mine")
    put(f"{DATA}/uninstall.sh", "echo broken >&2; exit 3\n")
    r = client.post("/api/vibe/remove")
    assert r.status_code == 400 and r.get_json()["error"].startswith("the uninstaller failed: ") and "broken" in r.get_json()["error"]
    put(f"{DATA}/uninstall.sh", f"rm -f '{app}'\n")
    r = client.post("/api/vibe/remove")
    assert r.status_code == 200, r.get_json()
    assert r.get_json()["app"] is None and not os.path.exists(app)
    with open(f"{H}/Vibe/project/file") as f:
        assert f.read() == "mine"


def test_remove_waits_for_a_setup(client):
    install()
    put(f"{DATA}/uninstall.sh", "exit 0\n")
    put(f"{DATA}/setup.status", "running\n")
    r = client.post("/api/vibe/remove")
    assert r.status_code == 400 and r.get_json()["error"] == "a setup is running: wait until it is done"


# ---- what only the window can do without touching the real desktop ----

@tools_only
def test_setup_opens_a_terminal_with_a_quoted_folder(client):
    log = fake_tool("xdg-terminal-exec")
    folder = "~/My $(touch pwned)'; code"
    st = setup(client, folder=folder, folder_icon=False, source=False).get_json()
    assert st["setup"] == "running"
    for _ in range(50):
        if tool_calls("xdg-terminal-exec"):
            break
        time.sleep(0.1)
    line = tool_calls("xdg-terminal-exec")[0]
    assert line.startswith("bash -lc ")
    wrapper = line[len("bash -lc "):]
    assert shlex.quote(f"{H}/My $(touch pwned)'; code") in wrapper
    assert "--no-folder-icon" in wrapper and "--source" not in wrapper
    assert "set -o pipefail" in wrapper and "trap" in wrapper and "https://raw.githubusercontent.com/ahmad-el-abdallah/vibe/main/install.sh" in wrapper
    assert open(f"{DATA}/setup.status").read().strip() == "running"


@tools_only
@pytest.mark.parametrize("code,state", [(0, "ok"), (1, "failed")])
def test_the_wrapper_runs_the_local_installer_and_reports(client, code, state):
    fake_tool("xdg-terminal-exec")
    put(f"{H}/Documents/vibe/install.sh", f"#!/bin/bash\nprintf '%s\\n' \"$@\" > '{H}/args'\nexit {code}\n", 0o755)
    setup(client, folder="~/My $(touch pwned)'; code", folder_icon=True, source=True)
    for _ in range(50):
        if tool_calls("xdg-terminal-exec"):
            break
        time.sleep(0.1)
    wrapper = tool_calls("xdg-terminal-exec")[0][len("bash -lc "):]
    subprocess.run(["bash", "-c", wrapper], cwd=H, stdin=subprocess.DEVNULL, capture_output=True, timeout=20)
    with open(f"{H}/args") as f:
        assert f.read().splitlines() == ["--folder", f"{H}/My $(touch pwned)'; code", "--source"]
    assert not os.path.exists(f"{H}/pwned")
    assert status(client)["setup"] == state


@tools_only
def test_setup_refuses_without_a_session_and_while_running(start_service):
    other = start_service({**SERVICE_ENV, "WAYLAND_DISPLAY": "", "DISPLAY": ""})
    fake_tool("xdg-terminal-exec")
    r = other.client.post("/api/vibe/setup", json={"folder": "~/Vibe"})
    assert r.status_code == 400 and "desktop session" in r.get_json()["error"]
    assert tool_calls("xdg-terminal-exec") == []
    assert other.client.get("/api/vibe").get_json()["setup"] == "idle"


@tools_only
def test_a_terminal_that_cannot_start_marks_the_setup_failed(client):
    r = setup(client, folder="~/Vibe")                    # no xdg-terminal-exec on the PATH
    assert r.status_code == 400 and r.get_json()["error"].startswith("could not open a terminal")
    assert status(client)["setup"] == "failed"


@tools_only
def test_a_terminal_that_exits_with_an_error_marks_the_setup_failed(client):
    fake_script("xdg-terminal-exec", "exit 1")
    assert setup(client, folder="~/Vibe").get_json()["setup"] in ("running", "failed")
    for _ in range(50):
        if status(client)["setup"] == "failed":
            break
        time.sleep(0.1)
    assert status(client)["setup"] == "failed"
    assert setup(client, folder="~/Vibe").status_code == 200   # a failed setup does not lock the page


@tools_only
def test_open_starts_vibe_and_needs_a_session(client, start_service):
    app = install()
    put(app, f"#!/bin/sh\necho started > '{H}/started'\n", 0o755)
    assert client.post("/api/vibe/open").get_json() == {"ok": True}
    for _ in range(50):
        if os.path.exists(f"{H}/started"):
            break
        time.sleep(0.1)
    assert os.path.exists(f"{H}/started")
    other = start_service({**SERVICE_ENV, "WAYLAND_DISPLAY": "", "DISPLAY": ""})
    r = other.client.post("/api/vibe/open")
    assert r.status_code == 400 and r.get_json()["error"] == "no logged-in desktop session"
