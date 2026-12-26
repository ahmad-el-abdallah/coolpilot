"""Set up Omo Agent (the local LLM): what the page learns from the installer's files and the app's config, the models, the running server, and which
default model the Omo Agent window starts with. The URLs keep the product's old name, /api/omega-agent.

Same arrangement as test_vibe_app.py: the Python service answers as root's helper, the window answers itself after the switch (window/src/tools/omo.cpp),
and only the tests marked "tools only" start a terminal or an app, which the Python service would do on the real desktop."""
import json
import os
import socket
import subprocess
import sys
import time

import pytest

import faketree
from conftest import SOCKET_MODE, free_port
from faketree import BIN, SESSION_HOME, fake_script, fake_tool, tool_calls

USES_TOOLS = True
NVCC = os.path.join(SESSION_HOME, "nvcc")
SERVICE_ENV = {"COOLPILOT_OMEGA_HOME": SESSION_HOME, "COOLPILOT_NVCC": NVCC, "WAYLAND_DISPLAY": "wayland-test", "COOLPILOT_WAYLAND_DISPLAY": "wayland-test"}
tools_only = pytest.mark.skipif(not SOCKET_MODE, reason="would open a terminal on the real desktop through the Python service")
H = SESSION_HOME
DATA = f"{H}/.local/share/omo-agent"
APP = f"{H}/.local/bin/omo-agent"
CONFIG = f"{H}/.config/omo-agent/config.json"
MODELS = f"{H}/omo-models"
STALE_AFTER = 6 * 3600


@pytest.fixture(autouse=True)
def env_program():
    os.symlink("/usr/bin/env", os.path.join(BIN, "env"))


@pytest.fixture(autouse=True)
def quiet_port():
    """The app's config names a port nobody listens on, so a server of the real machine (8100) is never asked."""
    put(CONFIG, json.dumps({"api_port": free_port()}))


def put(path, text="", mode=0o644):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)
    os.chmod(path, mode)


def config():
    with open(CONFIG) as f:
        return json.load(f)


def put_config(**keys):
    put(CONFIG, json.dumps({"api_port": free_port(), **keys}))


def status(client):
    r = client.get("/api/omega-agent")
    assert r.status_code == 200
    return r.get_json()


def model(folder, name=None, size=None, files=None):
    d = f"{MODELS}/{folder}"
    os.makedirs(d, exist_ok=True)
    cfg = {"architectures": ["X"]}
    if name:
        cfg["omega_gguf"] = {"name": name}
    put(f"{d}/config.json", json.dumps(cfg))
    if size is not None:
        put(f"{d}/gguf.json", json.dumps({"size": size}))
    return os.path.realpath(d)


def test_status_of_a_bare_machine(client):
    os.remove(CONFIG)
    st = status(client)
    assert set(st) == {"nvidia", "cuda", "installer", "engine", "app", "model", "models", "default_model", "running_model", "service", "setup", "log_tail"}
    assert st["setup"] == "idle" and st["installer"] is None and st["cuda"] is False
    assert not (st["engine"] or st["app"] or st["model"]) and st["models"] == [] and st["log_tail"] == [] and isinstance(st["nvidia"], bool)
    assert st["default_model"] == f"{H}/omo-models/qwen4-uncensored-iq2xs.omega"


def test_nvidia_is_there_when_nvidia_smi_is(client):
    fake_tool("nvidia-smi")
    assert status(client)["nvidia"] is True


def test_status_reads_the_installers_files(client):
    put(f"{DATA}/setup.status", "ok\n")
    put(f"{DATA}/install.log", "\n".join(f"line {i}" for i in range(100)) + "\n")
    put(NVCC)
    put(f"{H}/omo-agent/install.sh")
    put(f"{H}/omo-agent/c/qwen38")
    put(APP)
    os.makedirs(f"{MODELS}/qwen4-uncensored-iq2xs.omega")
    st = status(client)
    assert st["setup"] == "ok" and st["cuda"] and st["engine"] and st["app"] and st["model"]
    assert st["installer"] == f"{H}/omo-agent/install.sh"
    assert len(st["log_tail"]) == 40 and st["log_tail"][-1] == "line 99" and st["log_tail"][0] == "line 60"


def test_the_installer_may_be_in_one_of_three_places(client):
    put(f"{H}/Documents/omo-agent/install.sh")
    assert status(client)["installer"] == f"{H}/Documents/omo-agent/install.sh"
    put(f"{H}/Vibe/omo-agent/install.sh")
    assert status(client)["installer"] == f"{H}/Vibe/omo-agent/install.sh"
    put(f"{H}/omo-agent/install.sh")
    assert status(client)["installer"] == f"{H}/omo-agent/install.sh"


def test_the_engine_is_found_through_the_apps_config(client):
    put_config(omega=f"{H}/elsewhere/c/omega", model=f"{H}/m")
    put(f"{H}/elsewhere/c/qwen38")
    os.makedirs(f"{H}/m")
    st = status(client)
    assert st["engine"] and st["model"]


def test_a_broken_config_is_an_empty_one(client):
    put(CONFIG, "{broken")
    assert status(client)["default_model"] == f"{H}/omo-models/qwen4-uncensored-iq2xs.omega"
    put(CONFIG, "[1, 2]")
    assert status(client)["setup"] == "idle"


def test_unknown_or_stale_state_is_idle(client):
    path = f"{DATA}/setup.status"
    put(path, "something odd\n")
    assert status(client)["setup"] == "idle"
    put(path, "running\n")
    assert status(client)["setup"] == "running"
    old = time.time() - STALE_AFTER - 60
    os.utime(path, (old, old))
    assert status(client)["setup"] == "idle"


def test_installed_models_with_names_sizes_and_the_default(client):
    fast = model("qwen4-uncensored-iq2xs.omega", "Fast IQ2_XS", 24_229_947_872)
    quality = model("qwen4-uncensored.omega", "Quality IQ3_S", 31_088_349_664)
    coder = model("qwen3-coder-30b")
    put(f"{coder}/model-00000.safetensors", "x" * 1000)
    os.symlink("/etc/hostname", f"{coder}/a-link")
    os.makedirs(f"{MODELS}/not-a-model")
    os.makedirs(f"{MODELS}/.hidden/inside")
    put(f"{MODELS}/.hidden/config.json", "{}")
    put(f"{MODELS}/a-file", "x")
    put_config(model=quality)
    st = status(client)
    rows = {os.path.basename(m["path"]): m for m in st["models"]}
    assert [os.path.basename(m["path"]) for m in st["models"]] == ["qwen3-coder-30b", "qwen4-uncensored-iq2xs.omega", "qwen4-uncensored.omega"]
    assert rows["qwen4-uncensored-iq2xs.omega"]["name"] == "Fast IQ2_XS" and rows["qwen4-uncensored-iq2xs.omega"]["bytes"] == 24_229_947_872
    assert rows["qwen3-coder-30b"]["name"] == "qwen3-coder-30b"             # no picker name: the folder's
    assert rows["qwen3-coder-30b"]["bytes"] == os.path.getsize(f"{coder}/config.json") + 1000     # no gguf.json: its files, links not followed
    assert [m["default"] for m in st["models"]].count(True) == 1 and rows["qwen4-uncensored.omega"]["default"]
    assert st["default_model"] == quality and st["model"] and st["running_model"] is None and not any(m["running"] for m in st["models"])
    assert fast == rows["qwen4-uncensored-iq2xs.omega"]["path"]
    assert set(rows["qwen3-coder-30b"]) == {"path", "name", "bytes", "default", "running"}


def test_a_blank_picker_name_is_the_folders(client):
    d = model("m")
    put(f"{d}/config.json", json.dumps({"omega_gguf": {"name": "   "}}))
    assert status(client)["models"][0]["name"] == "m"
    put(f"{d}/config.json", json.dumps({"omega_gguf": {"name": "  Nice  "}}))
    assert status(client)["models"][0]["name"] == "Nice"


SERVE = '''
import http.server, sys
class H(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200 if self.path == "/health" else 404)
        self.send_header("Content-Length", "0")
        self.end_headers()
    def log_message(self, *a): pass
http.server.HTTPServer(("127.0.0.1", int(sys.argv[1])), H).serve_forever()
'''


@pytest.fixture
def serving():
    """A server that answers /health on a free port, as `omega serve` does, and a pidfile in /tmp like the real one. serving(model, verb) -> port."""
    started = []

    def start(model_path, verb="serve", relative_to=None):
        port = free_port()
        p = subprocess.Popen([sys.executable, "-c", SERVE, str(port), verb], cwd=relative_to or "/", stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        started.append((p, port))
        for _ in range(100):
            try:
                socket.create_connection(("127.0.0.1", port), 0.2).close()
                break
            except OSError:
                time.sleep(0.05)
        with open(f"/tmp/omega-serve-{port}.pid", "w") as f:
            f.write(f"{p.pid} {model_path}\n")
        return port
    yield start
    for p, port in started:
        p.kill()
        p.wait()
        try:
            os.remove(f"/tmp/omega-serve-{port}.pid")
        except OSError:
            pass


@pytest.mark.parametrize("verb", ["serve", "web"])   # `omega web` (the window) runs the same server in its own process
def test_the_running_model_comes_from_the_serve_pidfile(client, serving, verb):
    fast = model("qwen4-uncensored-iq2xs.omega", "Fast", 1)
    other = model("other.omega", "Other", 2)
    port = serving(fast, verb)
    put(CONFIG, json.dumps({"api_port": port}))
    st = status(client)
    assert st["service"] is True and st["running_model"] == fast
    assert {m["name"]: m["running"] for m in st["models"]} == {"Fast": True, "Other": False}
    assert other


def test_a_relative_model_path_is_read_from_the_servers_folder(client, serving):
    fast = model("m.omega", "M", 1)
    port = serving("m.omega", relative_to=MODELS)
    put(CONFIG, json.dumps({"api_port": port}))
    assert status(client)["running_model"] == fast


def test_a_pidfile_of_a_process_that_does_not_serve_is_refused(client, serving):
    fast = model("m.omega", "M", 1)
    port = serving(fast, verb="something")
    put(CONFIG, json.dumps({"api_port": port}))
    st = status(client)
    assert st["service"] is True and st["running_model"] is None


def test_no_server_means_no_running_model(client):
    model("m.omega", "M", 1)
    with open(f"/tmp/omega-serve-{json.load(open(CONFIG))['api_port']}.pid", "w") as f:       # a pidfile alone proves nothing
        f.write(f"{os.getpid()} {MODELS}/m.omega\n")
    try:
        st = status(client)
    finally:
        os.remove(f"/tmp/omega-serve-{json.load(open(CONFIG))['api_port']}.pid")
    assert st["service"] is False and st["running_model"] is None


def test_set_default_model(client):
    fast = model("qwen4-uncensored-iq2xs.omega", "Fast", 1)
    quality = model("qwen4-uncensored.omega", "Quality", 2)
    os.remove(CONFIG)
    r = client.post("/api/omega-agent/default", json={"path": fast})
    assert r.status_code == 400 and "no config" in r.get_json()["error"]
    put(CONFIG, json.dumps({"model": quality, "vram": 8, "models": {"x": {"ctx": 8192}}}))
    r = client.post("/api/omega-agent/default", json={"path": fast})
    assert r.status_code == 200 and r.get_json()["default_model"] == fast
    assert config() == {"model": fast, "vram": 8, "models": {"x": {"ctx": 8192}}}      # the other keys stay
    for bad in (None, "", 5, H, "/etc", f"{MODELS}/missing", MODELS):
        r = client.post("/api/omega-agent/default", json={"path": bad})
        assert r.status_code == 400 and r.get_json()["error"], bad
    assert client.post("/api/omega-agent/default", json={}).get_json()["error"] == "no model given"
    assert config()["model"] == fast                                                 # unchanged by the refusals
    assert not os.path.exists(CONFIG + ".tmp")


def test_the_refusals_have_their_words(client):
    fast = model("m.omega", "M", 1)
    put_config()
    assert client.post("/api/omega-agent/default", json={"path": "/etc"}).get_json()["error"] == "not one of the installed models"
    os.remove(CONFIG)
    assert client.post("/api/omega-agent/default", json={"path": fast}).get_json()["error"] == "the Omo Agent app has no config yet: run Set up first"


def test_a_model_given_by_a_link_is_the_real_folder(client):
    fast = model("real.omega", "R", 1)
    os.symlink(fast, f"{MODELS}/linked.omega")
    put_config()
    rows = status(client)["models"]
    assert [m["path"] for m in rows] == [fast, fast]              # both entries lead to the same folder


def test_setup_needs_a_whitelisted_variant_and_booleans(client):
    for bad in ("fastest", "fast; rm -rf ~", 1, ["fast"], {"x": 1}):
        r = client.post("/api/omega-agent/setup", json={"variant": bad})
        assert r.status_code == 400 and r.get_json()["error"] == "variant must be one of: none, fast, quality, both", bad
    for bad in ({"model": "yes"}, {"model": True, "cpu": 1}, {"cpu": "no"}):
        r = client.post("/api/omega-agent/setup", json=bad)
        assert r.status_code == 400 and r.get_json()["error"] == "model and cpu must be true or false"
    assert status(client)["setup"] == "idle"


def test_setup_refuses_while_one_is_running(client):
    put(f"{DATA}/setup.status", "running\n")
    r = client.post("/api/omega-agent/setup", json={"variant": "fast"})
    assert r.status_code == 400 and "already running" in r.get_json()["error"]


def test_open_needs_the_app(client):
    r = client.post("/api/omega-agent/open")
    assert r.status_code == 400 and r.get_json()["error"] == "the Omo Agent app is not installed: run Set up first"


# ---- what only the window can do without touching the real desktop ----

def wait_for(path_or_calls, how=None):
    for _ in range(60):
        if how() if how else os.path.exists(path_or_calls):
            return True
        time.sleep(0.1)
    return False


@tools_only
def test_setup_opens_a_terminal_with_fixed_flags(client):
    fake_tool("xdg-terminal-exec")
    assert client.post("/api/omega-agent/setup", json={"variant": "fast"}).get_json()["setup"] == "running"
    assert wait_for(None, lambda: tool_calls("xdg-terminal-exec"))
    line = tool_calls("xdg-terminal-exec")[0]
    assert line.startswith("bash -lc ")
    wrapper = line[len("bash -lc "):]
    assert "--yes --model fast" in wrapper and "--no-model" not in wrapper and "--cpu" not in wrapper
    assert "set -o pipefail" in wrapper and "trap" in wrapper and "https://raw.githubusercontent.com/ahmad-el-abdallah/omo-agent/main/install.sh" in wrapper
    assert open(f"{DATA}/setup.status").read().strip() == "running"
    assert client.post("/api/omega-agent/setup", json={}).status_code == 400          # already running


@tools_only
@pytest.mark.parametrize("body,flags", [({"model": False}, "--no-model"), ({"variant": "none", "cpu": True}, "--no-model --cpu"),
                                        ({"variant": "both", "cpu": True}, "--yes --model both --cpu"), ({"variant": "quality"}, "--yes --model quality"),
                                        ({}, "--yes --model fast"), ({"model": True}, "--yes --model fast")])
def test_the_flags_follow_the_choice(client, body, flags):
    fake_tool("xdg-terminal-exec")
    assert client.post("/api/omega-agent/setup", json=body).status_code == 200
    assert wait_for(None, lambda: tool_calls("xdg-terminal-exec"))
    assert f"exec \"$d/install.sh\" {flags}; fi" in tool_calls("xdg-terminal-exec")[0]


@tools_only
@pytest.mark.parametrize("code,state,variant,cpu,args", [(0, "ok", "none", False, "--no-model"), (1, "failed", "fast", True, "--yes --model fast --cpu"),
                                                        (0, "ok", "both", False, "--yes --model both")])
def test_the_wrapper_reports_ok_and_failed_and_passes_the_flags(client, code, state, variant, cpu, args):
    fake_tool("xdg-terminal-exec")
    put(f"{H}/omo-agent/install.sh", f"#!/bin/sh\necho \"$@\" > '{H}/args'\nexit {code}\n", 0o755)
    client.post("/api/omega-agent/setup", json={"variant": variant, "cpu": cpu})
    assert wait_for(None, lambda: tool_calls("xdg-terminal-exec"))
    wrapper = tool_calls("xdg-terminal-exec")[0][len("bash -lc "):]
    subprocess.run(["bash", "-n", "-c", wrapper], check=True)
    subprocess.run(["bash", "-c", wrapper], env={"HOME": H, "PATH": "/usr/bin:/bin"}, stdin=subprocess.DEVNULL, capture_output=True, timeout=30)
    assert open(f"{H}/args").read().strip() == args
    assert status(client)["setup"] == state


@tools_only
def test_setup_refuses_without_a_session(start_service):
    other = start_service({**SERVICE_ENV, "WAYLAND_DISPLAY": "", "DISPLAY": ""})
    fake_tool("xdg-terminal-exec")
    r = other.client.post("/api/omega-agent/setup", json={"variant": "fast"})
    assert r.status_code == 400 and "desktop session" in r.get_json()["error"]
    assert tool_calls("xdg-terminal-exec") == [] and other.client.get("/api/omega-agent").get_json()["setup"] == "idle"


@tools_only
def test_a_terminal_that_cannot_start_marks_the_setup_failed(client):
    r = client.post("/api/omega-agent/setup", json={"variant": "fast"})        # no xdg-terminal-exec on the PATH
    assert r.status_code == 400 and r.get_json()["error"].startswith("could not open a terminal")
    assert status(client)["setup"] == "failed"
    assert open(f"{DATA}/setup.status").read().strip() == "failed"


@tools_only
def test_a_terminal_that_exits_with_an_error_does_not_lock_the_page(client):
    fake_script("xdg-terminal-exec", "exit 1")
    assert client.post("/api/omega-agent/setup", json={"variant": "fast"}).status_code == 200
    assert wait_for(None, lambda: status(client)["setup"] == "failed")
    assert open(f"{DATA}/setup.status").read().strip() == "failed"
    assert client.post("/api/omega-agent/setup", json={"variant": "fast"}).status_code == 200      # and the next attempt is allowed


@tools_only
def test_open_starts_the_app_and_needs_a_session(client, start_service):
    put(APP, f"#!/bin/sh\necho started > '{H}/started'\n", 0o755)
    assert client.post("/api/omega-agent/open").get_json() == {"ok": True}
    assert wait_for(f"{H}/started")
    other = start_service({**SERVICE_ENV, "WAYLAND_DISPLAY": "", "DISPLAY": ""})
    r = other.client.post("/api/omega-agent/open")
    assert r.status_code == 400 and r.get_json()["error"] == "no logged-in desktop session"
