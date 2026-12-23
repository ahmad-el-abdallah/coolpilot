"""Omo Agent setup page: status from the installer's files, and the terminal launch (never started here)."""
import json
import os
import time

import pytest

from coolpilot import omo_agent


@pytest.fixture
def home(tmp_path, monkeypatch):
    """Point every omega_agent path at a temp home and capture what would be launched."""
    h = str(tmp_path)
    data = os.path.join(h, ".local/share/omo-agent")
    monkeypatch.setattr(omo_agent, "HOME", h)
    monkeypatch.setattr(omo_agent, "DATA", data)
    monkeypatch.setattr(omo_agent, "STATUS_FILE", os.path.join(data, "setup.status"))
    monkeypatch.setattr(omo_agent, "LOG_FILE", os.path.join(data, "install.log"))
    monkeypatch.setattr(omo_agent, "APP_CONFIG", os.path.join(h, ".config/omo-agent/config.json"))
    monkeypatch.setattr(omo_agent, "APP_BIN", os.path.join(h, ".local/bin/omo-agent"))
    monkeypatch.setattr(omo_agent, "INSTALLERS", [os.path.join(h, "omo-agent/install.sh")])
    monkeypatch.setattr(omo_agent, "NVCC", os.path.join(h, "nvcc"))
    monkeypatch.setattr(omo_agent, "MODELS_ROOT", os.path.join(h, "omo-models"))
    monkeypatch.setattr(omo_agent, "DEFAULT_MODEL", os.path.join(h, "omo-models/qwen4-uncensored-iq2xs.omega"))
    monkeypatch.setattr(omo_agent, "PIDFILE_DIR", os.path.join(h, "tmp"))
    launched = []
    monkeypatch.setattr(omo_agent, "_launch", lambda cmd: launched.append(cmd))
    monkeypatch.setattr(omo_agent, "_has_session", lambda: True)
    monkeypatch.setattr(omo_agent, "_service_up", lambda port: False)
    return tmp_path, launched


def put(path, text=""):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)


def test_status_of_a_bare_machine(home):
    st = omo_agent.status()
    assert st["setup"] == "idle" and st["installer"] is None
    assert not (st["cuda"] or st["engine"] or st["app"] or st["model"] or st["service"])
    assert st["log_tail"] == []


def test_status_reads_installer_files(home):
    tmp, _ = home
    put(omo_agent.STATUS_FILE, "ok\n")
    put(omo_agent.LOG_FILE, "\n".join(f"line {i}" for i in range(100)) + "\n")
    put(str(tmp / "nvcc"))
    put(str(tmp / "omo-agent/install.sh"))
    put(str(tmp / "omo-agent/c/qwen38"))
    put(omo_agent.APP_BIN)
    os.makedirs(tmp / "omo-models/qwen4-uncensored-iq2xs.omega")
    st = omo_agent.status()
    assert st["setup"] == "ok" and st["cuda"] and st["engine"] and st["app"] and st["model"]
    assert st["installer"].endswith("omo-agent/install.sh")
    assert len(st["log_tail"]) == omo_agent.LOG_LINES and st["log_tail"][-1] == "line 99"


def test_engine_found_through_the_app_config(home):
    tmp, _ = home
    put(omo_agent.APP_CONFIG, json.dumps({"omega": str(tmp / "elsewhere/c/omega"), "model": str(tmp / "m")}))
    put(str(tmp / "elsewhere/c/qwen38"))
    os.makedirs(tmp / "m")
    st = omo_agent.status()
    assert st["engine"] and st["model"]


def test_unknown_or_stale_state_is_idle(home):
    put(omo_agent.STATUS_FILE, "something odd\n")
    assert omo_agent.status()["setup"] == "idle"
    put(omo_agent.STATUS_FILE, "running\n")
    assert omo_agent.status()["setup"] == "running"
    old = time.time() - omo_agent.STALE_AFTER - 60
    os.utime(omo_agent.STATUS_FILE, (old, old))
    assert omo_agent.status()["setup"] == "idle"


def test_setup_launches_a_terminal_with_fixed_flags(home):
    _, launched = home
    omo_agent.start_setup("fast", False)
    cmd = launched[0]
    assert cmd[:3] == ["xdg-terminal-exec", "bash", "-lc"]
    wrapper = cmd[3]
    assert "--yes --model fast" in wrapper and "--no-model" not in wrapper and "--cpu" not in wrapper
    assert "set -o pipefail" in wrapper and "trap" in wrapper and omo_agent.SETUP_URL in wrapper
    assert open(omo_agent.STATUS_FILE).read().strip() == "running"


def test_setup_flags_without_the_model_and_cpu_only(home):
    _, launched = home
    omo_agent.start_setup("none", True)
    wrapper = launched[0][3]
    assert "--no-model" in wrapper and "--cpu" in wrapper and "--yes" not in wrapper and "--model " not in wrapper


def test_setup_refuses_while_running_and_without_a_session(home, monkeypatch):
    _, launched = home
    omo_agent.start_setup("fast", False)
    with pytest.raises(omo_agent.OmoAgentError, match="already running"):
        omo_agent.start_setup("fast", False)
    assert len(launched) == 1
    os.remove(omo_agent.STATUS_FILE)
    monkeypatch.setattr(omo_agent, "_has_session", lambda: False)
    with pytest.raises(omo_agent.OmoAgentError, match="desktop session"):
        omo_agent.start_setup("fast", False)
    assert len(launched) == 1


def test_failed_launch_marks_the_setup_failed(home, monkeypatch):
    def boom(cmd):
        raise OSError("no terminal")
    monkeypatch.setattr(omo_agent, "_launch", boom)
    with pytest.raises(omo_agent.OmoAgentError, match="could not open a terminal"):
        omo_agent.start_setup("fast", False)
    assert open(omo_agent.STATUS_FILE).read().strip() == "failed"


def test_open_needs_the_app(home):
    tmp, launched = home
    with pytest.raises(omo_agent.OmoAgentError, match="not installed"):
        omo_agent.open_app()
    put(omo_agent.APP_BIN)
    assert omo_agent.open_app() == {"ok": True}
    assert launched == [[omo_agent.APP_BIN]]


def test_routes(client, home):
    _, launched = home
    assert client.get("/api/omega-agent").get_json()["setup"] == "idle"
    assert client.get("/api/omega-agent", headers={"X-CoolPilot-Token": ""}).status_code in (401, 403)
    assert client.post("/api/omega-agent/setup", json={"model": "yes"}).status_code == 400
    assert client.post("/api/omega-agent/setup", json={"model": True, "cpu": 1}).status_code == 400
    assert launched == []
    assert client.post("/api/omega-agent/setup", json={"model": False}).get_json()["setup"] == "running"
    assert len(launched) == 1 and "--no-model" in launched[0][3]
    assert client.post("/api/omega-agent/setup", json={}).status_code == 400   # already running
    assert client.post("/api/omega-agent/open").status_code == 400             # app not installed


def test_setup_route_takes_a_whitelisted_variant(client, home):
    _, launched = home
    for bad in ("fastest", "fast; rm -rf ~", 1, ["fast"], {"x": 1}):
        assert client.post("/api/omega-agent/setup", json={"variant": bad}).status_code == 400
    assert launched == []
    assert client.post("/api/omega-agent/setup", json={"variant": "both", "cpu": True}).status_code == 200
    assert "--yes --model both --cpu" in launched[0][3]


def test_setup_refuses_an_unknown_variant_directly(home):
    _, launched = home
    with pytest.raises(omo_agent.OmoAgentError, match="unknown model choice"):
        omo_agent.start_setup("--cpu; reboot", False)
    assert launched == [] and not os.path.exists(omo_agent.STATUS_FILE)


def _model(tmp, folder, name=None, size=None):
    d = tmp / "omo-models" / folder
    d.mkdir(parents=True)
    cfg = {"architectures": ["X"]}
    if name:
        cfg["omega_gguf"] = {"name": name}
    (d / "config.json").write_text(json.dumps(cfg))
    if size is not None:
        (d / "gguf.json").write_text(json.dumps({"size": size}))
    return str(d)


def test_installed_models_with_names_sizes_and_the_default(home):
    tmp, _ = home
    fast = _model(tmp, "qwen4-uncensored-iq2xs.omega", "Fast IQ2_XS", 24_229_947_872)
    quality = _model(tmp, "qwen4-uncensored.omega", "Quality IQ3_S", 31_088_349_664)
    coder = _model(tmp, "qwen3-coder-30b")
    put(os.path.join(coder, "model-00000.safetensors"), "x" * 1000)
    (tmp / "omo-models/not-a-model").mkdir()
    (tmp / "omo-models/.hidden").mkdir()
    put(omo_agent.APP_CONFIG, json.dumps({"model": quality}))
    st = omo_agent.status()
    rows = {os.path.basename(m["path"]): m for m in st["models"]}
    assert set(rows) == {"qwen4-uncensored-iq2xs.omega", "qwen4-uncensored.omega", "qwen3-coder-30b"}
    assert rows["qwen4-uncensored-iq2xs.omega"]["name"] == "Fast IQ2_XS"
    assert rows["qwen4-uncensored-iq2xs.omega"]["bytes"] == 24_229_947_872
    assert rows["qwen3-coder-30b"]["name"] == "qwen3-coder-30b"           # no picker name: the folder's
    assert rows["qwen3-coder-30b"]["bytes"] >= 1000                       # no gguf.json: its files
    assert [m["default"] for m in st["models"]].count(True) == 1 and rows["qwen4-uncensored.omega"]["default"]
    assert st["default_model"] == os.path.realpath(quality) and st["model"]
    assert st["running_model"] is None and not any(m["running"] for m in st["models"])
    assert os.path.realpath(fast) == rows["qwen4-uncensored-iq2xs.omega"]["path"]


def test_the_running_model_comes_from_the_serve_pidfile(home, monkeypatch):
    tmp, _ = home
    fast = _model(tmp, "qwen4-uncensored-iq2xs.omega", "Fast", 1)
    monkeypatch.setattr(omo_agent, "_service_up", lambda port: True)
    # this test process plays the serve: its cmdline must hold "serve", so check that reading works and a non-serve is refused
    put(os.path.join(omo_agent.PIDFILE_DIR, "omega-serve-8100.pid"), f"{os.getpid()} {fast}\n")
    assert omo_agent.status()["running_model"] is None                     # pytest's cmdline has no "serve"
    monkeypatch.setattr(omo_agent, "_running_model", lambda port: os.path.realpath(fast))
    st = omo_agent.status()
    assert st["running_model"] == os.path.realpath(fast)
    assert [m["running"] for m in st["models"]] == [True]


@pytest.mark.parametrize("verb", ["serve", "web"])   # `omega web` (the window) runs the server in its own process
def test_running_model_reads_a_real_serve_process(home, verb):
    import subprocess
    tmp, _ = home
    fast = _model(tmp, "m.omega", "M", 1)
    # a process whose argv holds "serve" (like `omega serve`), started in the models folder with a relative model path
    # (a builtin that waits on stdin: conftest sets PATH to nothing, so no `sleep`)
    p = subprocess.Popen(["/usr/bin/bash", "-c", "read -r -t 30 x", verb], cwd=str(tmp / "omo-models"),
                         stdin=subprocess.PIPE)
    deadline = time.time() + 5
    while verb.encode() not in open(f"/proc/{p.pid}/cmdline", "rb").read() and time.time() < deadline:
        time.sleep(0.01)   # right after the fork the child's cmdline can still read empty
    try:
        put(os.path.join(omo_agent.PIDFILE_DIR, "omega-serve-8100.pid"), f"{p.pid} m.omega\n")
        assert omo_agent._running_model(8100) == os.path.realpath(fast)
        assert omo_agent._running_model(8101) is None                       # no pidfile for that port
    finally:
        p.kill(); p.wait(); p.stdin.close()
    assert omo_agent._running_model(8100) is None                           # the process is gone


def test_set_default_model(home):
    tmp, _ = home
    fast = _model(tmp, "qwen4-uncensored-iq2xs.omega", "Fast", 1)
    quality = _model(tmp, "qwen4-uncensored.omega", "Quality", 2)
    with pytest.raises(omo_agent.OmoAgentError, match="no config"):
        omo_agent.set_default_model(fast)
    put(omo_agent.APP_CONFIG, json.dumps({"model": quality, "vram": 8, "models": {"x": {"ctx": 8192}}}))
    st = omo_agent.set_default_model(fast)
    cfg = json.load(open(omo_agent.APP_CONFIG))
    assert cfg == {"model": os.path.realpath(fast), "vram": 8, "models": {"x": {"ctx": 8192}}}   # other keys kept
    assert st["default_model"] == os.path.realpath(fast)
    for bad in (None, "", 5, str(tmp), "/etc", str(tmp / "omo-models/missing"), str(tmp / "omo-models")):
        with pytest.raises(omo_agent.OmoAgentError):
            omo_agent.set_default_model(bad)
    assert json.load(open(omo_agent.APP_CONFIG))["model"] == os.path.realpath(fast)       # unchanged by the refusals
    assert not os.path.exists(omo_agent.APP_CONFIG + ".tmp")


def test_default_route(client, home):
    tmp, _ = home
    fast = _model(tmp, "qwen4-uncensored-iq2xs.omega", "Fast", 1)
    put(omo_agent.APP_CONFIG, json.dumps({"model": "/nowhere"}))
    assert client.post("/api/omega-agent/default", json={"path": "/etc"}).status_code == 400
    assert client.post("/api/omega-agent/default", json={}).status_code == 400
    r = client.post("/api/omega-agent/default", json={"path": fast})
    assert r.status_code == 200 and r.get_json()["default_model"] == os.path.realpath(fast)


class _Dead:
    """A terminal launcher that exited with an error (no terminal found, wrong display...)."""
    returncode = 1

    def poll(self):
        return self.returncode


def test_a_launcher_that_died_does_not_lock_the_page(home, monkeypatch):
    omo_agent.start_setup("fast", False)
    assert omo_agent.status()["setup"] == "running"
    monkeypatch.setattr(omo_agent, "_setup_proc", _Dead())
    assert omo_agent.status()["setup"] == "failed"
    assert open(omo_agent.STATUS_FILE).read().strip() == "failed"
    omo_agent.start_setup("fast", False)   # and the next attempt is allowed
    assert omo_agent.status()["setup"] == "running"


def _run_wrapper(tmp, exit_code, variant="none", cpu=False):
    """Execute the real wrapper with a stub installer; PATH is cleared by conftest, so be explicit."""
    import subprocess
    stub = tmp / "omo-agent/install.sh"
    stub.parent.mkdir(parents=True, exist_ok=True)
    stub.write_text(f'#!/bin/sh\necho "$@" > "{tmp}/args"\nexit {exit_code}\n')
    stub.chmod(0o755)
    put(omo_agent.STATUS_FILE, "running\n")
    wrapper = omo_agent._wrapper(variant, cpu)
    subprocess.run(["/usr/bin/bash", "-n", "-c", wrapper], check=True)   # parses
    subprocess.run(["/usr/bin/bash", "-c", wrapper], env={"HOME": str(tmp), "PATH": "/usr/bin:/bin"},
                   stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=30)
    return open(omo_agent.STATUS_FILE).read().strip(), (tmp / "args").read_text().strip()


def test_the_wrapper_reports_ok_and_failed_and_passes_the_flags(home):
    tmp, _ = home
    assert _run_wrapper(tmp, 0) == ("ok", "--no-model")
    assert _run_wrapper(tmp, 1, variant="fast", cpu=True) == ("failed", "--yes --model fast --cpu")
    assert _run_wrapper(tmp, 0, variant="both") == ("ok", "--yes --model both")
    assert _run_wrapper(tmp, 0, variant="quality") == ("ok", "--yes --model quality")


def test_set_default_model_reports_a_failed_write(home, monkeypatch):
    tmp, _ = home
    fast = _model(tmp, "qwen4-uncensored-iq2xs.omega", "Fast", 1)
    put(omo_agent.APP_CONFIG, json.dumps({"model": "/nowhere"}))
    real_replace = os.replace

    def boom(src, dst):
        raise PermissionError(13, "Permission denied")
    monkeypatch.setattr(omo_agent.os, "replace", boom)
    with pytest.raises(omo_agent.OmoAgentError, match="could not write"):
        omo_agent.set_default_model(fast)
    monkeypatch.setattr(omo_agent.os, "replace", real_replace)
    assert json.load(open(omo_agent.APP_CONFIG))["model"] == "/nowhere"
    assert not os.path.exists(omo_agent.APP_CONFIG + ".tmp")
