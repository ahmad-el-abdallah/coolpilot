"""Set up and open colibri (a local LLM engine) from the web UI.

The installer is https://github.com/ahmad-el-abdallah/colibri-setup (install.sh). It needs sudo for
pacman/CUDA, so it is NOT run by this root backend: it is opened in a terminal in the desktop
user's own session, where the password prompt works. The installer reports through a status file
(`running|ok|failed`) and a log in ~/.local/share/colibri-app/, which this module only reads.
"""
from __future__ import annotations

import json
import os
import shlex
import subprocess
import threading
import time
import urllib.request

from . import diag

# COOLPILOT_COLIBRI_HOME replaces the user's home for every path here (tests).
HOME = os.environ.get("COOLPILOT_COLIBRI_HOME") or diag.HOME
DATA = os.path.join(HOME, ".local/share/colibri-app")
STATUS_FILE = os.path.join(DATA, "setup.status")
LOG_FILE = os.path.join(DATA, "install.log")
APP_CONFIG = os.path.join(HOME, ".config/colibri-app/config.json")
APP_BIN = os.path.join(HOME, ".local/bin/colibri-app")
INSTALLERS = [os.path.join(HOME, "colibri-setup/install.sh"),
              os.path.join(HOME, "Documents/colibri-setup/install.sh")]
DEFAULT_MODEL = os.path.join(HOME, "models/qwen4-uncensored.colibri")
NVCC = os.environ.get("COOLPILOT_NVCC", "/opt/cuda/bin/nvcc")
SETUP_URL = "https://raw.githubusercontent.com/ahmad-el-abdallah/colibri-setup/main/install.sh"
STALE_AFTER = 6 * 3600   # a "running" status this old is a leftover, not a live install
LOG_LINES = 40

_lock = threading.Lock()
_setup_proc: subprocess.Popen | None = None   # the terminal launcher, to notice one that failed to start


class ColibriError(RuntimeError):
    pass


def _config() -> dict:
    try:
        with open(APP_CONFIG) as f:
            cfg = json.load(f)
        return cfg if isinstance(cfg, dict) else {}
    except (OSError, ValueError):
        return {}


def _setup_state() -> str:
    global _setup_proc
    try:
        with open(STATUS_FILE) as f:
            state = f.read().strip()
        age = time.time() - os.path.getmtime(STATUS_FILE)
    except OSError:
        return "idle"
    if state == "running":
        # the terminal never started (no terminal found, wrong display...): the installer cannot
        # report anything, so do not leave the page locked for hours
        proc = _setup_proc
        if proc is not None and proc.poll() not in (None, 0):
            _write_status("failed")
            _setup_proc = None
            return "failed"
        if age > STALE_AFTER:
            return "idle"
    return state if state in ("running", "ok", "failed") else "idle"


def _log_tail() -> list[str]:
    try:
        with open(LOG_FILE, errors="replace") as f:
            return [ln.rstrip("\n") for ln in f.readlines()[-LOG_LINES:]]
    except OSError:
        return []


def _installer() -> str | None:
    return next((p for p in INSTALLERS if os.path.isfile(p)), None)


def _engine(cfg: dict, installer: str | None) -> bool:
    candidates = []
    if cfg.get("coli"):
        candidates.append(os.path.join(os.path.dirname(str(cfg["coli"])), "qwen38"))
    if installer:
        candidates.append(os.path.join(os.path.dirname(installer), "colibri/c/qwen38"))
    return any(os.path.isfile(p) for p in candidates)


def _service_up(port: int) -> bool:
    try:
        with urllib.request.urlopen(f"http://127.0.0.1:{port}/health", timeout=0.5) as r:
            return r.status == 200
    except Exception:
        return False


def status() -> dict:
    cfg = _config()
    installer = _installer()
    port = cfg.get("api_port") if isinstance(cfg.get("api_port"), int) else 8100
    return {
        "nvidia": diag.nvidia_present(),
        "cuda": os.path.isfile(NVCC),
        "installer": installer,
        "engine": _engine(cfg, installer),
        "app": os.path.isfile(APP_BIN),
        "model": os.path.isdir(str(cfg.get("model") or DEFAULT_MODEL)),
        "service": _service_up(port),
        "setup": _setup_state(),
        "log_tail": _log_tail(),
    }


def _wrapper(model: bool, cpu: bool) -> str:
    """The shell run in the terminal. Always leaves ok/failed in the status file: pipefail makes a
    failed `curl | bash` count, and a trap makes closing the terminal mid-run count too."""
    flags = " ".join(["--yes" if model else "--no-model", *(["--cpu"] if cpu else [])])
    st = shlex.quote(STATUS_FILE)
    return (
        f"trap 'echo failed > {st}' HUP TERM; set -o pipefail; "
        "( for d in \"$HOME/colibri-setup\" \"$HOME/Documents/colibri-setup\"; do "
        f"if [ -x \"$d/install.sh\" ]; then exec \"$d/install.sh\" {flags}; fi; done; "
        f"curl -fsSL {SETUP_URL} | bash -s -- {flags} ); rc=$?; "
        f"[ \"$(cat {st} 2>/dev/null)\" = running ] && {{ [ $rc -eq 0 ] && echo ok > {st} || echo failed > {st}; }}; "
        "echo; read -rp 'Press Enter to close. '"
    )


def _write_status(state: str) -> None:
    os.makedirs(DATA, exist_ok=True)
    with open(STATUS_FILE, "w") as f:
        f.write(state + "\n")
    if os.getuid() == 0:   # the installer runs as the user and must be able to overwrite it
        pw = diag._pw
        for p in (DATA, STATUS_FILE):
            os.chown(p, pw.pw_uid, pw.pw_gid)


def _launch(cmd: list[str]) -> subprocess.Popen:
    return subprocess.Popen(diag._as_user(cmd), stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                            stderr=subprocess.DEVNULL, start_new_session=True)


def _has_session() -> bool:
    env = diag.session_env()
    return bool(env.get("WAYLAND_DISPLAY") or env.get("DISPLAY"))


def start_setup(model: bool, cpu: bool) -> dict:
    global _setup_proc
    with _lock:
        if _setup_state() == "running":
            raise ColibriError("a setup is already running")
        if not _has_session():
            raise ColibriError("no logged-in desktop session to open a terminal in")
        _write_status("running")
        try:
            _setup_proc = _launch(["xdg-terminal-exec", "bash", "-lc", _wrapper(bool(model), bool(cpu))])
        except OSError as e:
            _write_status("failed")
            raise ColibriError(f"could not open a terminal: {e}") from e
    return status()


def open_colibri() -> dict:
    if not os.path.isfile(APP_BIN):
        raise ColibriError("the colibri app is not installed: run Set up first")
    if not _has_session():
        raise ColibriError("no logged-in desktop session")
    try:
        _launch([APP_BIN])
    except OSError as e:
        raise ColibriError(f"could not start colibri: {e}") from e
    return {"ok": True}
