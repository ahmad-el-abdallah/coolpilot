"""Colibri setup page: status from the installer's files, and the terminal launch (never started here)."""
import json
import os
import time

import pytest

from coolpilot import colibri


@pytest.fixture
def home(tmp_path, monkeypatch):
    """Point every colibri path at a temp home and capture what would be launched."""
    h = str(tmp_path)
    data = os.path.join(h, ".local/share/colibri-app")
    monkeypatch.setattr(colibri, "HOME", h)
    monkeypatch.setattr(colibri, "DATA", data)
    monkeypatch.setattr(colibri, "STATUS_FILE", os.path.join(data, "setup.status"))
    monkeypatch.setattr(colibri, "LOG_FILE", os.path.join(data, "install.log"))
    monkeypatch.setattr(colibri, "APP_CONFIG", os.path.join(h, ".config/colibri-app/config.json"))
    monkeypatch.setattr(colibri, "APP_BIN", os.path.join(h, ".local/bin/colibri-app"))
    monkeypatch.setattr(colibri, "INSTALLERS", [os.path.join(h, "colibri-setup/install.sh")])
    monkeypatch.setattr(colibri, "NVCC", os.path.join(h, "nvcc"))
    monkeypatch.setattr(colibri, "DEFAULT_MODEL", os.path.join(h, "models/qwen4-uncensored.colibri"))
    launched = []
    monkeypatch.setattr(colibri, "_launch", lambda cmd: launched.append(cmd))
    monkeypatch.setattr(colibri, "_has_session", lambda: True)
    monkeypatch.setattr(colibri, "_service_up", lambda port: False)
    return tmp_path, launched


def put(path, text=""):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)


def test_status_of_a_bare_machine(home):
    st = colibri.status()
    assert st["setup"] == "idle" and st["installer"] is None
    assert not (st["cuda"] or st["engine"] or st["app"] or st["model"] or st["service"])
    assert st["log_tail"] == []


def test_status_reads_installer_files(home):
    tmp, _ = home
    put(colibri.STATUS_FILE, "ok\n")
    put(colibri.LOG_FILE, "\n".join(f"line {i}" for i in range(100)) + "\n")
    put(str(tmp / "nvcc"))
    put(str(tmp / "colibri-setup/install.sh"))
    put(str(tmp / "colibri-setup/colibri/c/qwen38"))
    put(colibri.APP_BIN)
    os.makedirs(tmp / "models/qwen4-uncensored.colibri")
    st = colibri.status()
    assert st["setup"] == "ok" and st["cuda"] and st["engine"] and st["app"] and st["model"]
    assert st["installer"].endswith("colibri-setup/install.sh")
    assert len(st["log_tail"]) == colibri.LOG_LINES and st["log_tail"][-1] == "line 99"


def test_engine_found_through_the_app_config(home):
    tmp, _ = home
    put(colibri.APP_CONFIG, json.dumps({"coli": str(tmp / "elsewhere/c/coli"), "model": str(tmp / "m")}))
    put(str(tmp / "elsewhere/c/qwen38"))
    os.makedirs(tmp / "m")
    st = colibri.status()
    assert st["engine"] and st["model"]


def test_unknown_or_stale_state_is_idle(home):
    put(colibri.STATUS_FILE, "something odd\n")
    assert colibri.status()["setup"] == "idle"
    put(colibri.STATUS_FILE, "running\n")
    assert colibri.status()["setup"] == "running"
    old = time.time() - colibri.STALE_AFTER - 60
    os.utime(colibri.STATUS_FILE, (old, old))
    assert colibri.status()["setup"] == "idle"


def test_setup_launches_a_terminal_with_fixed_flags(home):
    _, launched = home
    colibri.start_setup(True, False)
    cmd = launched[0]
    assert cmd[:3] == ["xdg-terminal-exec", "bash", "-lc"]
    wrapper = cmd[3]
    assert "--yes" in wrapper and "--no-model" not in wrapper and "--cpu" not in wrapper
    assert "set -o pipefail" in wrapper and "trap" in wrapper and colibri.SETUP_URL in wrapper
    assert open(colibri.STATUS_FILE).read().strip() == "running"


def test_setup_flags_without_the_model_and_cpu_only(home):
    _, launched = home
    colibri.start_setup(False, True)
    wrapper = launched[0][3]
    assert "--no-model" in wrapper and "--cpu" in wrapper and "--yes" not in wrapper


def test_setup_refuses_while_running_and_without_a_session(home, monkeypatch):
    _, launched = home
    colibri.start_setup(True, False)
    with pytest.raises(colibri.ColibriError, match="already running"):
        colibri.start_setup(True, False)
    assert len(launched) == 1
    os.remove(colibri.STATUS_FILE)
    monkeypatch.setattr(colibri, "_has_session", lambda: False)
    with pytest.raises(colibri.ColibriError, match="desktop session"):
        colibri.start_setup(True, False)
    assert len(launched) == 1


def test_failed_launch_marks_the_setup_failed(home, monkeypatch):
    def boom(cmd):
        raise OSError("no terminal")
    monkeypatch.setattr(colibri, "_launch", boom)
    with pytest.raises(colibri.ColibriError, match="could not open a terminal"):
        colibri.start_setup(True, False)
    assert open(colibri.STATUS_FILE).read().strip() == "failed"


def test_open_needs_the_app(home):
    tmp, launched = home
    with pytest.raises(colibri.ColibriError, match="not installed"):
        colibri.open_colibri()
    put(colibri.APP_BIN)
    assert colibri.open_colibri() == {"ok": True}
    assert launched == [[colibri.APP_BIN]]


def test_routes(client, home):
    _, launched = home
    assert client.get("/api/colibri").get_json()["setup"] == "idle"
    assert client.get("/api/colibri", headers={"X-CoolPilot-Token": ""}).status_code in (401, 403)
    assert client.post("/api/colibri/setup", json={"model": "yes"}).status_code == 400
    assert client.post("/api/colibri/setup", json={"model": True, "cpu": 1}).status_code == 400
    assert launched == []
    assert client.post("/api/colibri/setup", json={"model": False}).get_json()["setup"] == "running"
    assert len(launched) == 1 and "--no-model" in launched[0][3]
    assert client.post("/api/colibri/setup", json={}).status_code == 400   # already running
    assert client.post("/api/colibri/open").status_code == 400             # app not installed


class _Dead:
    """A terminal launcher that exited with an error (no terminal found, wrong display...)."""
    returncode = 1

    def poll(self):
        return self.returncode


def test_a_launcher_that_died_does_not_lock_the_page(home, monkeypatch):
    colibri.start_setup(True, False)
    assert colibri.status()["setup"] == "running"
    monkeypatch.setattr(colibri, "_setup_proc", _Dead())
    assert colibri.status()["setup"] == "failed"
    assert open(colibri.STATUS_FILE).read().strip() == "failed"
    colibri.start_setup(True, False)   # and the next attempt is allowed
    assert colibri.status()["setup"] == "running"


def _run_wrapper(tmp, exit_code, model=False, cpu=False):
    """Execute the real wrapper with a stub installer; PATH is cleared by conftest, so be explicit."""
    import subprocess
    stub = tmp / "colibri-setup/install.sh"
    stub.parent.mkdir(parents=True, exist_ok=True)
    stub.write_text(f'#!/bin/sh\necho "$@" > "{tmp}/args"\nexit {exit_code}\n')
    stub.chmod(0o755)
    put(colibri.STATUS_FILE, "running\n")
    wrapper = colibri._wrapper(model, cpu)
    subprocess.run(["/usr/bin/bash", "-n", "-c", wrapper], check=True)   # parses
    subprocess.run(["/usr/bin/bash", "-c", wrapper], env={"HOME": str(tmp), "PATH": "/usr/bin:/bin"},
                   stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=30)
    return open(colibri.STATUS_FILE).read().strip(), (tmp / "args").read_text().strip()


def test_the_wrapper_reports_ok_and_failed_and_passes_the_flags(home):
    tmp, _ = home
    assert _run_wrapper(tmp, 0) == ("ok", "--no-model")
    assert _run_wrapper(tmp, 1, model=True, cpu=True) == ("failed", "--yes --cpu")
