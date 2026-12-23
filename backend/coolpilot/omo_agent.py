"""Set up and open Omo Agent (a local LLM engine) from the web UI.

The installer is https://github.com/ahmad-el-abdallah/omo-agent (install.sh). It needs sudo for
pacman/CUDA, so it is NOT run by this root backend: it is opened in a terminal in the desktop
user's own session, where the password prompt works. The installer reports through a status file
(`running|ok|failed`) and a log in ~/.local/share/omo-agent/, which this module only reads.
"""
from __future__ import annotations

import json
import os
import shlex
import subprocess
import threading
import time
import urllib.request

from .desktop import target_user
from .monitoring import crash_diagnostics

# COOLPILOT_OMEGA_HOME replaces the user's home for every path here (tests).
HOME = os.environ.get("COOLPILOT_OMEGA_HOME") or target_user.HOME
DATA = os.path.join(HOME, ".local/share/omo-agent")
STATUS_FILE = os.path.join(DATA, "setup.status")
LOG_FILE = os.path.join(DATA, "install.log")
APP_CONFIG = os.path.join(HOME, ".config/omo-agent/config.json")
APP_BIN = os.path.join(HOME, ".local/bin/omo-agent")
INSTALLERS = [os.path.join(HOME, "omo-agent/install.sh"),
              os.path.join(HOME, "Vibe/omo-agent/install.sh"),
              os.path.join(HOME, "Documents/omo-agent/install.sh")]
MODELS_ROOT = os.path.join(HOME, "omo-models")   # where the installer imports models and the app's picker looks
DEFAULT_MODEL = os.path.join(MODELS_ROOT, "qwen4-uncensored-iq2xs.omega")   # what install.sh picks first (fast)
PIDFILE_DIR = "/tmp"   # `omega serve` writes omega-serve-<port>.pid there: "<pid> <model path>"
# install.sh --model choices; nothing else from a request reaches the installer's command line
VARIANTS = ("none", "fast", "quality", "both")
NVCC = os.environ.get("COOLPILOT_NVCC", "/opt/cuda/bin/nvcc")
SETUP_URL = "https://raw.githubusercontent.com/ahmad-el-abdallah/omo-agent/main/install.sh"
STALE_AFTER = 6 * 3600   # a "running" status this old is a leftover, not a live install
LOG_LINES = 40

_lock = threading.Lock()
_setup_proc: subprocess.Popen | None = None   # the terminal launcher, to notice one that failed to start


class OmoAgentError(RuntimeError):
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
    if cfg.get("omega"):
        candidates.append(os.path.join(os.path.dirname(str(cfg["omega"])), "qwen38"))
    if installer:
        candidates.append(os.path.join(os.path.dirname(installer), "c/qwen38"))
    return any(os.path.isfile(p) for p in candidates)


def _service_up(port: int) -> bool:
    try:
        with urllib.request.urlopen(f"http://127.0.0.1:{port}/health", timeout=0.5) as r:
            return r.status == 200
    except Exception:
        return False


def _real(path) -> str | None:
    return os.path.realpath(os.path.expanduser(str(path))) if path else None


_sizes: dict[tuple[str, float], int] = {}   # (folder, its mtime) -> bytes, so the 2 s poll does not walk 19 GB folders


def _folder_bytes(path: str) -> int | None:
    """An imported GGUF's size from its gguf.json, else the folder's own files (links not followed)."""
    try:
        with open(os.path.join(path, "gguf.json")) as f:
            size = json.load(f).get("size")
        if isinstance(size, int):
            return size
    except (OSError, ValueError, AttributeError):
        pass
    try:
        key = (path, os.path.getmtime(path))
    except OSError:
        return None
    if key not in _sizes:
        total = 0
        for root, _, files in os.walk(path):
            for name in files:
                p = os.path.join(root, name)
                if not os.path.islink(p):
                    try:
                        total += os.path.getsize(p)
                    except OSError:
                        pass
        _sizes[key] = total
    return _sizes[key]


def _model_name(path: str) -> str:
    """The name the app's picker shows: the import's omega_gguf.name, else the folder name."""
    try:
        with open(os.path.join(path, "config.json")) as f:
            gg = json.load(f).get("omega_gguf")
        if isinstance(gg, dict) and isinstance(gg.get("name"), str) and gg["name"].strip():
            return gg["name"].strip()
    except (OSError, ValueError, AttributeError):
        pass
    return os.path.basename(path)


def _running_model(port: int) -> str | None:
    """The model folder the `omega serve` on this port was started with (its pidfile, checked against /proc)."""
    try:
        with open(os.path.join(PIDFILE_DIR, f"omega-serve-{port}.pid")) as f:
            pid_s, _, model = f.read().strip().partition(" ")
        pid = int(pid_s)
        with open(f"/proc/{pid}/cmdline", "rb") as f:
            argv = f.read().split(b"\0")
        # `omega serve`, or `omega web` (the Omo Agent window's way), which runs the same server in its own process
        if not ({b"serve", b"web"} & set(argv)) or not model:
            return None
        if not os.path.isabs(os.path.expanduser(model)):
            model = os.path.join(os.readlink(f"/proc/{pid}/cwd"), model)
        return _real(model)
    except (OSError, ValueError):
        return None


def _models(cfg: dict, running: str | None) -> list[dict]:
    """The models the installer and the app's picker know: the folders of MODELS_ROOT Omo Agent can load."""
    default = _real(cfg.get("model") or DEFAULT_MODEL)
    rows = []
    try:
        names = sorted(os.listdir(MODELS_ROOT))
    except OSError:
        return rows
    for entry in names:
        d = os.path.join(MODELS_ROOT, entry)
        if entry.startswith(".") or not os.path.isdir(d):
            continue
        if not any(os.path.isfile(os.path.join(d, f)) for f in ("config.json", "gguf.json")):
            continue
        real = _real(d)
        rows.append({"path": real, "name": _model_name(d), "bytes": _folder_bytes(d),
                     "default": real == default, "running": real == running})
    return rows


def status() -> dict:
    cfg = _config()
    installer = _installer()
    port = cfg.get("api_port") if isinstance(cfg.get("api_port"), int) else 8100
    service = _service_up(port)
    running = _running_model(port) if service else None
    default = cfg.get("model") or DEFAULT_MODEL
    return {
        "nvidia": crash_diagnostics.nvidia_present(),
        "cuda": os.path.isfile(NVCC),
        "installer": installer,
        "engine": _engine(cfg, installer),
        "app": os.path.isfile(APP_BIN),
        "model": os.path.isdir(str(default)),
        "models": _models(cfg, running),
        "default_model": _real(default),
        "running_model": running,
        "service": service,
        "setup": _setup_state(),
        "log_tail": _log_tail(),
    }


def set_default_model(path) -> dict:
    """Point the Omo Agent window at another installed model (its config's `model`); applies on its next start."""
    if not isinstance(path, str) or not path:
        raise OmoAgentError("no model given")
    cfg = _config()
    real = _real(path)
    if real not in {m["path"] for m in _models(cfg, None)}:
        raise OmoAgentError("not one of the installed models")
    if not os.path.isfile(APP_CONFIG):
        raise OmoAgentError("the Omo Agent app has no config yet: run Set up first")
    cfg["model"] = real
    tmp = APP_CONFIG + ".tmp"
    try:
        with open(tmp, "w") as f:
            json.dump(cfg, f, indent=2)
        if os.getuid() == 0:   # the app runs as the user and rewrites its own config
            os.chown(tmp, target_user.ACCOUNT.pw_uid, target_user.ACCOUNT.pw_gid)
        os.replace(tmp, APP_CONFIG)
    except OSError as e:
        try:
            os.remove(tmp)
        except OSError:
            pass
        raise OmoAgentError(f"could not write the Omo Agent app's config: {e.strerror or e}") from e
    return status()


def _wrapper(variant: str, cpu: bool) -> str:
    """The shell run in the terminal. Always leaves ok/failed in the status file: pipefail makes a
    failed `curl | bash` count, and a trap makes closing the terminal mid-run count too."""
    if variant not in VARIANTS:
        raise OmoAgentError(f"unknown model choice: {variant}")
    model = ["--no-model"] if variant == "none" else ["--yes", "--model", variant]
    flags = " ".join([*model, *(["--cpu"] if cpu else [])])
    st = shlex.quote(STATUS_FILE)
    return (
        f"trap 'echo failed > {st}' HUP TERM; set -o pipefail; "
        "( for d in \"$HOME/omo-agent\" \"$HOME/Vibe/omo-agent\" \"$HOME/Documents/omo-agent\"; do "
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
        pw = target_user.ACCOUNT
        for p in (DATA, STATUS_FILE):
            os.chown(p, pw.pw_uid, pw.pw_gid)


def _launch(cmd: list[str]) -> subprocess.Popen:
    return subprocess.Popen(target_user.as_user(cmd), stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                            stderr=subprocess.DEVNULL, start_new_session=True)


def _has_session() -> bool:
    env = target_user.session_env()
    return bool(env.get("WAYLAND_DISPLAY") or env.get("DISPLAY"))


def start_setup(variant: str, cpu: bool) -> dict:
    global _setup_proc
    if variant not in VARIANTS:
        raise OmoAgentError(f"unknown model choice: {variant}")
    with _lock:
        if _setup_state() == "running":
            raise OmoAgentError("a setup is already running")
        if not _has_session():
            raise OmoAgentError("no logged-in desktop session to open a terminal in")
        _write_status("running")
        try:
            _setup_proc = _launch(["xdg-terminal-exec", "bash", "-lc", _wrapper(variant, bool(cpu))])
        except OSError as e:
            _write_status("failed")
            raise OmoAgentError(f"could not open a terminal: {e}") from e
    return status()


def open_app() -> dict:
    if not os.path.isfile(APP_BIN):
        raise OmoAgentError("the Omo Agent app is not installed: run Set up first")
    if not _has_session():
        raise OmoAgentError("no logged-in desktop session")
    try:
        _launch([APP_BIN])
    except OSError as e:
        raise OmoAgentError(f"could not start Omo Agent: {e}") from e
    return {"ok": True}
