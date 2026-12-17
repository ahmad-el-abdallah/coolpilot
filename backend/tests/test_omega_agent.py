"""Omega Agent setup page: status from the installer's files, and the terminal launch (never started here)."""
import json
import os
import time

import pytest

from coolpilot import omega_agent


@pytest.fixture
def home(tmp_path, monkeypatch):
    """Point every omega_agent path at a temp home and capture what would be launched."""
    h = str(tmp_path)
    data = os.path.join(h, ".local/share/omega-agent")
    monkeypatch.setattr(omega_agent, "HOME", h)
    monkeypatch.setattr(omega_agent, "DATA", data)
    monkeypatch.setattr(omega_agent, "STATUS_FILE", os.path.join(data, "setup.status"))
    monkeypatch.setattr(omega_agent, "LOG_FILE", os.path.join(data, "install.log"))
    monkeypatch.setattr(omega_agent, "APP_CONFIG", os.path.join(h, ".config/omega-agent/config.json"))
    monkeypatch.setattr(omega_agent, "APP_BIN", os.path.join(h, ".local/bin/omega-agent"))
    monkeypatch.setattr(omega_agent, "INSTALLERS", [os.path.join(h, "omega-agent/install.sh")])
    monkeypatch.setattr(omega_agent, "NVCC", os.path.join(h, "nvcc"))
    monkeypatch.setattr(omega_agent, "MODELS_ROOT", os.path.join(h, "omega-models"))
    monkeypatch.setattr(omega_agent, "DEFAULT_MODEL", os.path.join(h, "omega-models/qwen4-uncensored-iq2xs.omega"))
    monkeypatch.setattr(omega_agent, "PIDFILE_DIR", os.path.join(h, "tmp"))
    launched = []
    monkeypatch.setattr(omega_agent, "_launch", lambda cmd: launched.append(cmd))
    monkeypatch.setattr(omega_agent, "_has_session", lambda: True)
    monkeypatch.setattr(omega_agent, "_service_up", lambda port: False)
    return tmp_path, launched


def put(path, text=""):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)


def test_status_of_a_bare_machine(home):
    st = omega_agent.status()
    assert st["setup"] == "idle" and st["installer"] is None
    assert not (st["cuda"] or st["engine"] or st["app"] or st["model"] or st["service"])
    assert st["log_tail"] == []


def test_status_reads_installer_files(home):
    tmp, _ = home
    put(omega_agent.STATUS_FILE, "ok\n")
    put(omega_agent.LOG_FILE, "\n".join(f"line {i}" for i in range(100)) + "\n")
    put(str(tmp / "nvcc"))
    put(str(tmp / "omega-agent/install.sh"))
    put(str(tmp / "omega-agent/c/qwen38"))
    put(omega_agent.APP_BIN)
    os.makedirs(tmp / "omega-models/qwen4-uncensored-iq2xs.omega")
    st = omega_agent.status()
    assert st["setup"] == "ok" and st["cuda"] and st["engine"] and st["app"] and st["model"]
    assert st["installer"].endswith("omega-agent/install.sh")
    assert len(st["log_tail"]) == omega_agent.LOG_LINES and st["log_tail"][-1] == "line 99"


def test_engine_found_through_the_app_config(home):
    tmp, _ = home
    put(omega_agent.APP_CONFIG, json.dumps({"omega": str(tmp / "elsewhere/c/omega"), "model": str(tmp / "m")}))
    put(str(tmp / "elsewhere/c/qwen38"))
    os.makedirs(tmp / "m")
    st = omega_agent.status()
    assert st["engine"] and st["model"]


def test_unknown_or_stale_state_is_idle(home):
    put(omega_agent.STATUS_FILE, "something odd\n")
    assert omega_agent.status()["setup"] == "idle"
    put(omega_agent.STATUS_FILE, "running\n")
    assert omega_agent.status()["setup"] == "running"
    old = time.time() - omega_agent.STALE_AFTER - 60
    os.utime(omega_agent.STATUS_FILE, (old, old))
    assert omega_agent.status()["setup"] == "idle"


def test_setup_launches_a_terminal_with_fixed_flags(home):
    _, launched = home
    omega_agent.start_setup("fast", False)
    cmd = launched[0]
    assert cmd[:3] == ["xdg-terminal-exec", "bash", "-lc"]
    wrapper = cmd[3]
    assert "--yes --model fast" in wrapper and "--no-model" not in wrapper and "--cpu" not in wrapper
    assert "set -o pipefail" in wrapper and "trap" in wrapper and omega_agent.SETUP_URL in wrapper
    assert open(omega_agent.STATUS_FILE).read().strip() == "running"


def test_setup_flags_without_the_model_and_cpu_only(home):
    _, launched = home
    omega_agent.start_setup("none", True)
    wrapper = launched[0][3]
    assert "--no-model" in wrapper and "--cpu" in wrapper and "--yes" not in wrapper and "--model " not in wrapper


def test_setup_refuses_while_running_and_without_a_session(home, monkeypatch):
    _, launched = home
    omega_agent.start_setup("fast", False)
    with pytest.raises(omega_agent.OmegaAgentError, match="already running"):
        omega_agent.start_setup("fast", False)
    assert len(launched) == 1
    os.remove(omega_agent.STATUS_FILE)
    monkeypatch.setattr(omega_agent, "_has_session", lambda: False)
    with pytest.raises(omega_agent.OmegaAgentError, match="desktop session"):
        omega_agent.start_setup("fast", False)
    assert len(launched) == 1


def test_failed_launch_marks_the_setup_failed(home, monkeypatch):
    def boom(cmd):
        raise OSError("no terminal")
    monkeypatch.setattr(omega_agent, "_launch", boom)
    with pytest.raises(omega_agent.OmegaAgentError, match="could not open a terminal"):
        omega_agent.start_setup("fast", False)
    assert open(omega_agent.STATUS_FILE).read().strip() == "failed"


def test_open_needs_the_app(home):
    tmp, launched = home
    with pytest.raises(omega_agent.OmegaAgentError, match="not installed"):
        omega_agent.open_omega_agent()
    put(omega_agent.APP_BIN)
    assert omega_agent.open_omega_agent() == {"ok": True}
    assert launched == [[omega_agent.APP_BIN]]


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
    with pytest.raises(omega_agent.OmegaAgentError, match="unknown model choice"):
        omega_agent.start_setup("--cpu; reboot", False)
    assert launched == [] and not os.path.exists(omega_agent.STATUS_FILE)


def _model(tmp, folder, name=None, size=None):
    d = tmp / "omega-models" / folder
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
    (tmp / "omega-models/not-a-model").mkdir()
    (tmp / "omega-models/.hidden").mkdir()
    put(omega_agent.APP_CONFIG, json.dumps({"model": quality}))
    st = omega_agent.status()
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
    monkeypatch.setattr(omega_agent, "_service_up", lambda port: True)
    # this test process plays the serve: its cmdline must hold "serve", so check that reading works and a non-serve is refused
    put(os.path.join(omega_agent.PIDFILE_DIR, "omega-serve-8100.pid"), f"{os.getpid()} {fast}\n")
    assert omega_agent.status()["running_model"] is None                     # pytest's cmdline has no "serve"
    monkeypatch.setattr(omega_agent, "_running_model", lambda port: os.path.realpath(fast))
    st = omega_agent.status()
    assert st["running_model"] == os.path.realpath(fast)
    assert [m["running"] for m in st["models"]] == [True]


@pytest.mark.parametrize("verb", ["serve", "web"])   # `omega web` (the window) runs the server in its own process
def test_running_model_reads_a_real_serve_process(home, verb):
    import subprocess
    tmp, _ = home
    fast = _model(tmp, "m.omega", "M", 1)
    # a process whose argv holds "serve" (like `omega serve`), started in the models folder with a relative model path
    # (a builtin that waits on stdin: conftest sets PATH to nothing, so no `sleep`)
    p = subprocess.Popen(["/usr/bin/bash", "-c", "read -r -t 30 x", verb], cwd=str(tmp / "omega-models"),
                         stdin=subprocess.PIPE)
    deadline = time.time() + 5
    while verb.encode() not in open(f"/proc/{p.pid}/cmdline", "rb").read() and time.time() < deadline:
        time.sleep(0.01)   # right after the fork the child's cmdline can still read empty
    try:
        put(os.path.join(omega_agent.PIDFILE_DIR, "omega-serve-8100.pid"), f"{p.pid} m.omega\n")
        assert omega_agent._running_model(8100) == os.path.realpath(fast)
        assert omega_agent._running_model(8101) is None                       # no pidfile for that port
    finally:
        p.kill(); p.wait(); p.stdin.close()
    assert omega_agent._running_model(8100) is None                           # the process is gone


def test_set_default_model(home):
    tmp, _ = home
    fast = _model(tmp, "qwen4-uncensored-iq2xs.omega", "Fast", 1)
    quality = _model(tmp, "qwen4-uncensored.omega", "Quality", 2)
    with pytest.raises(omega_agent.OmegaAgentError, match="no config"):
        omega_agent.set_default_model(fast)
    put(omega_agent.APP_CONFIG, json.dumps({"model": quality, "vram": 8, "models": {"x": {"ctx": 8192}}}))
    st = omega_agent.set_default_model(fast)
    cfg = json.load(open(omega_agent.APP_CONFIG))
    assert cfg == {"model": os.path.realpath(fast), "vram": 8, "models": {"x": {"ctx": 8192}}}   # other keys kept
    assert st["default_model"] == os.path.realpath(fast)
    for bad in (None, "", 5, str(tmp), "/etc", str(tmp / "omega-models/missing"), str(tmp / "omega-models")):
        with pytest.raises(omega_agent.OmegaAgentError):
            omega_agent.set_default_model(bad)
    assert json.load(open(omega_agent.APP_CONFIG))["model"] == os.path.realpath(fast)       # unchanged by the refusals
    assert not os.path.exists(omega_agent.APP_CONFIG + ".tmp")


def test_default_route(client, home):
    tmp, _ = home
    fast = _model(tmp, "qwen4-uncensored-iq2xs.omega", "Fast", 1)
    put(omega_agent.APP_CONFIG, json.dumps({"model": "/nowhere"}))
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
    omega_agent.start_setup("fast", False)
    assert omega_agent.status()["setup"] == "running"
    monkeypatch.setattr(omega_agent, "_setup_proc", _Dead())
    assert omega_agent.status()["setup"] == "failed"
    assert open(omega_agent.STATUS_FILE).read().strip() == "failed"
    omega_agent.start_setup("fast", False)   # and the next attempt is allowed
    assert omega_agent.status()["setup"] == "running"


def _run_wrapper(tmp, exit_code, variant="none", cpu=False):
    """Execute the real wrapper with a stub installer; PATH is cleared by conftest, so be explicit."""
    import subprocess
    stub = tmp / "omega-agent/install.sh"
    stub.parent.mkdir(parents=True, exist_ok=True)
    stub.write_text(f'#!/bin/sh\necho "$@" > "{tmp}/args"\nexit {exit_code}\n')
    stub.chmod(0o755)
    put(omega_agent.STATUS_FILE, "running\n")
    wrapper = omega_agent._wrapper(variant, cpu)
    subprocess.run(["/usr/bin/bash", "-n", "-c", wrapper], check=True)   # parses
    subprocess.run(["/usr/bin/bash", "-c", wrapper], env={"HOME": str(tmp), "PATH": "/usr/bin:/bin"},
                   stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=30)
    return open(omega_agent.STATUS_FILE).read().strip(), (tmp / "args").read_text().strip()


def test_the_wrapper_reports_ok_and_failed_and_passes_the_flags(home):
    tmp, _ = home
    assert _run_wrapper(tmp, 0) == ("ok", "--no-model")
    assert _run_wrapper(tmp, 1, variant="fast", cpu=True) == ("failed", "--yes --model fast --cpu")
    assert _run_wrapper(tmp, 0, variant="both") == ("ok", "--yes --model both")
    assert _run_wrapper(tmp, 0, variant="quality") == ("ok", "--yes --model quality")


def test_set_default_model_reports_a_failed_write(home, monkeypatch):
    tmp, _ = home
    fast = _model(tmp, "qwen4-uncensored-iq2xs.omega", "Fast", 1)
    put(omega_agent.APP_CONFIG, json.dumps({"model": "/nowhere"}))
    real_replace = os.replace

    def boom(src, dst):
        raise PermissionError(13, "Permission denied")
    monkeypatch.setattr(omega_agent.os, "replace", boom)
    with pytest.raises(omega_agent.OmegaAgentError, match="could not write"):
        omega_agent.set_default_model(fast)
    monkeypatch.setattr(omega_agent.os, "replace", real_replace)
    assert json.load(open(omega_agent.APP_CONFIG))["model"] == "/nowhere"
    assert not os.path.exists(omega_agent.APP_CONFIG + ".tmp")
