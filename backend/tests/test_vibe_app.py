"""Set up Vibe page: status from the installer's files, folder checks, and the terminal launch (never started here)."""
import json
import os
import shlex
import subprocess
import time

import pytest

from coolpilot import vibe_app


@pytest.fixture
def home(tmp_path, monkeypatch):
    """A temp home, no real programs, and a list of what would be launched."""
    h = tmp_path / "home"
    h.mkdir()
    monkeypatch.setenv("PATH", "/usr/bin:/bin")   # conftest hides every program
    monkeypatch.setattr(vibe_app, "HOME", str(h))
    monkeypatch.setattr(vibe_app, "_answers", {})
    monkeypatch.setattr(vibe_app, "_setup_proc", None)
    monkeypatch.setattr(vibe_app, "_which", lambda name: None)
    launched = []
    monkeypatch.setattr(vibe_app, "_launch", lambda cmd: launched.append(cmd))
    monkeypatch.setattr(vibe_app, "_has_session", lambda: True)
    monkeypatch.setattr(vibe_app.target_user, "as_user", lambda cmd: ["env", f"HOME={h}", *cmd])
    return h, launched


def put(path, text="", mode=0o644):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)
    os.chmod(path, mode)


def install(h, name="vibe"):
    app = str(h / ".local/bin" / name)
    put(app, "#!/bin/sh\necho x >> \"$HOME/asked\"\necho 'vibe 1.2.3'\n", 0o755)
    put(vibe_app._data("installed"), app + "\n")
    return app


def test_status_of_a_bare_computer(home):
    st = vibe_app.status()
    assert st["setup"] == "idle" and st["folder"] == "~/Vibe" and st["app"] is None and st["account"] is None
    assert not (st["folder_exists"] or st["folder_icon"] or st["git"] or st["gh"] or st["source"])
    assert st["file_managers"] == [] and st["log_tail"] == []


def test_status_of_a_finished_setup(home, monkeypatch):
    h, _ = home
    monkeypatch.setattr(vibe_app, "_which", lambda name: f"/usr/bin/{name}" if name in ("git", "folio") else None)
    app = install(h)
    put(vibe_app._data("setup.status"), "ok\n")
    put(vibe_app._data("install.log"), "\n".join(f"line {i}" for i in range(100)) + "\n")
    put(str(h / ".local/share/icons/hicolor/scalable/places/folder-vibe.svg"))
    put(str(h / ".config/vibe/config.json"), json.dumps({"folder": "~/Code"}))
    (h / "Code").mkdir()
    st = vibe_app.status()
    assert st["setup"] == "ok" and st["folder"] == "~/Code" and st["folder_exists"] and st["folder_icon"] and st["git"]
    assert st["file_managers"] == ["Folio"]
    assert st["app"] == {"command": "vibe", "version": "1.2.3", "bytes": os.path.getsize(app)}
    assert len(st["log_tail"]) == vibe_app.LOG_LINES and st["log_tail"][-1] == "line 99"
    vibe_app.status()
    assert (h / "asked").read_text() == "x\n"   # the page polls: the version is asked once


def test_another_program_called_vibe_is_not_ours(home):
    h, launched = home
    put(str(h / ".local/bin/vibe"), "#!/bin/sh\necho mistral\n", 0o755)
    assert vibe_app.status()["app"] is None
    with pytest.raises(vibe_app.VibeAppError, match="not installed"):
        vibe_app.open_app()
    app = install(h, "vibe-app")
    assert vibe_app.status()["app"]["command"] == "vibe-app"
    vibe_app.open_app()
    assert launched == [[app]]


def test_only_the_account_name_reaches_the_page(home, monkeypatch):
    h, _ = home
    gh = str(h / "bin/gh")
    put(gh, "#!/bin/sh\n[ \"$*\" = 'config get -h github.com user' ] && echo someone\n", 0o755)
    monkeypatch.setattr(vibe_app, "_which", lambda name: gh if name == "gh" else None)
    assert vibe_app.status()["account"] is None   # gh has no account yet
    put(str(h / ".config/gh/hosts.yml"), "github.com:\n    user: someone\n    oauth_token: gho_secret\n")
    st = vibe_app.status()
    assert st["account"] == "someone" and "gho_secret" not in json.dumps(st)


def test_unknown_or_stale_state_is_idle(home):
    status_file = vibe_app._data("setup.status")
    put(status_file, "something odd\n")
    assert vibe_app.status()["setup"] == "idle"
    put(status_file, "running\n")
    assert vibe_app.status()["setup"] == "running"
    old = time.time() - vibe_app.STALE_AFTER - 60
    os.utime(status_file, (old, old))
    assert vibe_app.status()["setup"] == "idle"


def test_folders_inside_the_home_are_accepted(home):
    h, _ = home
    assert vibe_app.check_folder("~/Vibe") == f"{h}/Vibe"
    assert vibe_app.check_folder(f" {h}/My code/ ") == f"{h}/My code"


@pytest.mark.parametrize("bad", [None, 1, ["~/Vibe"], "", "  ", "~", "~/", "Vibe", "/", "/etc", "/tmp/x", "~root/x", "~/../x",
                                 "~/a/../../x", "~/a\nb", "~/a\0b", "~/" + "x" * 2000, "$HOME/Vibe"])
def test_other_folders_are_refused(home, bad):
    _, launched = home
    with pytest.raises(vibe_app.VibeAppError):
        vibe_app.start_setup(bad, True, True)
    assert launched == [] and vibe_app.status()["setup"] == "idle"


def test_a_home_with_a_similar_name_a_link_out_and_a_file_are_refused(home, tmp_path):
    h, _ = home
    os.symlink(tmp_path, h / "out")
    put(str(h / "file"))
    for bad in (f"{h}2/Vibe", "~/out/Vibe", "~/file"):
        with pytest.raises(vibe_app.VibeAppError):
            vibe_app.check_folder(bad)


def test_setup_launches_a_terminal_with_a_quoted_folder(home):
    h, launched = home
    vibe_app.start_setup("~/My $(touch pwned)'; code", False, False)
    assert launched[0][:3] == ["xdg-terminal-exec", "bash", "-lc"]
    wrapper = launched[0][3]
    assert shlex.quote(f"{h}/My $(touch pwned)'; code") in wrapper
    assert "--no-folder-icon" in wrapper and "--source" not in wrapper
    assert "set -o pipefail" in wrapper and "trap" in wrapper and vibe_app.SETUP_URL in wrapper
    assert open(vibe_app._data("setup.status")).read().strip() == "running"


@pytest.mark.parametrize("code,state", [(0, "ok"), (1, "failed")])
def test_the_wrapper_runs_the_local_installer_and_reports(home, code, state):
    h, launched = home
    put(str(h / "Documents/vibe/install.sh"), f"#!/bin/bash\nprintf '%s\\n' \"$@\" > '{h}/args'\nexit {code}\n", 0o755)
    vibe_app.start_setup("~/My $(touch pwned)'; code", True, True)
    subprocess.run(["bash", "-c", launched[0][3]], cwd=h, stdin=subprocess.DEVNULL, capture_output=True, timeout=20)
    assert (h / "args").read_text().splitlines() == ["--folder", f"{h}/My $(touch pwned)'; code", "--source"]
    assert not (h / "pwned").exists()
    assert vibe_app.status()["setup"] == state


def test_setup_refuses_while_running_and_without_a_session(home, monkeypatch):
    _, launched = home
    vibe_app.start_setup("~/Vibe", True, True)
    with pytest.raises(vibe_app.VibeAppError, match="already running"):
        vibe_app.start_setup("~/Vibe", True, True)
    os.remove(vibe_app._data("setup.status"))
    monkeypatch.setattr(vibe_app, "_has_session", lambda: False)
    with pytest.raises(vibe_app.VibeAppError, match="desktop session"):
        vibe_app.start_setup("~/Vibe", True, True)
    assert len(launched) == 1


def test_programs_belong_to_the_users_session_not_to_coolpilot(home, monkeypatch):
    monkeypatch.setattr(vibe_app.target_user, "session_env", lambda: {"DISPLAY": ":7"})
    monkeypatch.setattr(vibe_app.shutil, "which", lambda name, **_: f"/usr/bin/{name}")
    monkeypatch.setattr(vibe_app.os.path, "exists", lambda p: p.endswith("/systemd/private"))
    cmd = vibe_app._in_user_manager(["bash", "-c", "echo ${HOME}"])
    assert cmd[:2] == ["systemd-run", "--user"] and "--setenv=DISPLAY=:7" in cmd
    assert cmd[-4:] == ["--", "bash", "-c", "echo $${HOME}"]
    monkeypatch.setattr(vibe_app.os.path, "exists", lambda p: False)   # OpenRC
    assert vibe_app._in_user_manager(["vibe"]) == ["vibe"]


def test_failed_launch_marks_the_setup_failed(home, monkeypatch):
    def boom(cmd):
        raise OSError("no terminal")
    monkeypatch.setattr(vibe_app, "_launch", boom)
    with pytest.raises(vibe_app.VibeAppError, match="could not open a terminal"):
        vibe_app.start_setup("~/Vibe", True, True)
    assert vibe_app.status()["setup"] == "failed"


def test_remove_runs_vibes_own_uninstaller(home):
    h, _ = home
    with pytest.raises(vibe_app.VibeAppError, match="not installed"):
        vibe_app.remove()
    app = install(h)
    put(str(h / "Vibe/project/file"), "mine")
    put(vibe_app._data("uninstall.sh"), "echo broken >&2; exit 3\n")
    with pytest.raises(vibe_app.VibeAppError, match="broken"):
        vibe_app.remove()
    put(vibe_app._data("uninstall.sh"), f"rm -f '{app}'\n")
    assert vibe_app.remove()["app"] is None
    assert (h / "Vibe/project/file").read_text() == "mine"


def test_routes(client, home):
    _, launched = home
    assert client.get("/api/vibe").get_json()["setup"] == "idle"
    assert client.get("/api/vibe", headers={"X-CoolPilot-Token": ""}).status_code in (401, 403)
    for bad in ({"folder": "/etc"}, {"folder": 1}, {"folder_icon": "yes"}, {"source": 1}):
        assert client.post("/api/vibe/setup", json=bad).status_code == 400
    assert client.post("/api/vibe/open").status_code == 400
    assert client.post("/api/vibe/remove").status_code == 400
    assert launched == []
    assert client.post("/api/vibe/setup", json={"folder": "~/Vibe"}).get_json()["setup"] == "running"
    assert client.post("/api/vibe/setup", json={}).status_code == 400   # already running
    assert "--source" in launched[0][3] and "--no-folder-icon" not in launched[0][3]
