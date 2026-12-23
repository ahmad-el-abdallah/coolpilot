"""Set up, open and remove Vibe (a desktop app for code projects) from the web UI.

The installer is https://github.com/ahmad-el-abdallah/vibe (install.sh). It installs for one user and
asks for a password only for system packages, so it is NOT run by this root backend: it is opened in a
terminal in the desktop user's own session. It reports through a status file (`running|ok|failed`) and
a log in ~/.local/share/vibe/, which this module only reads. GitHub sign-in belongs to `gh`: the page
only learns the account's name, never a token or a repository.
"""
from __future__ import annotations

import json
import os
import shlex
import shutil
import subprocess
import threading
import time

from .desktop import target_user, user_files

# COOLPILOT_VIBE_HOME replaces the user's home for every path here (tests).
HOME = os.environ.get("COOLPILOT_VIBE_HOME") or target_user.HOME
SETUP_URL = "https://raw.githubusercontent.com/ahmad-el-abdallah/vibe/main/install.sh"
DEFAULT_FOLDER = "~/Vibe"
STALE_AFTER = 2 * 3600   # a "running" status this old is a leftover, not a live install
LOG_LINES = 40
FILE_MANAGERS = (("folio", "Folio"), ("nautilus", "GNOME Files"), ("dolphin", "Dolphin"), ("nemo", "Nemo"),
                 ("caja", "Caja"), ("thunar", "Thunar"), ("pcmanfm-qt", "PCManFM-Qt"), ("pcmanfm", "PCManFM"))

_lock = threading.Lock()
_setup_proc: subprocess.Popen | None = None   # the terminal launcher, to notice one that failed to start
_answers: dict[str, tuple[object, str]] = {}   # what a command said, until the file it depends on changes


class VibeAppError(RuntimeError):
    pass


def _in_home(*parts: str) -> str:
    return os.path.join(HOME, *parts)


def _data(name: str) -> str:
    return _in_home(".local/share/vibe", name)


def _lines(path: str) -> list[str]:
    try:
        with open(path, errors="replace") as f:
            return f.read().splitlines()
    except OSError:
        return []


def _which(name: str) -> str | None:
    return shutil.which(name, path=os.pathsep.join([_in_home(".local/bin"), "/usr/local/bin", "/usr/bin", "/bin"]))


def _tilde(path: str) -> str:
    return "~" + path[len(HOME):] if path == HOME or path.startswith(HOME + "/") else path


def _run_as_user(cmd: list[str], timeout: float = 5) -> subprocess.CompletedProcess:
    return subprocess.run(target_user.as_user(cmd), stdin=subprocess.DEVNULL, capture_output=True, text=True,
                          errors="replace", timeout=timeout, cwd="/")


def _answer(key: str, depends_on: str, cmd: list[str]) -> str:
    """The first line `cmd` prints, asked again only when the file `depends_on` changes: the page polls."""
    try:
        st = os.stat(depends_on)
    except OSError:
        return ""
    stamp = (depends_on, st.st_mtime_ns, st.st_size)
    known = _answers.get(key)
    if known and known[0] == stamp:
        return known[1]
    try:
        r = _run_as_user(cmd)
        text = r.stdout.strip().split("\n")[0][:80] if r.returncode == 0 else ""
    except (OSError, subprocess.TimeoutExpired):
        text = ""
    _answers[key] = (stamp, text)
    return text


def _app() -> str | None:
    """The installed command. Another program may be called `vibe`, so only what our installer listed counts."""
    ours = set(_lines(_data("installed")))
    return next((p for p in (_in_home(".local/bin", n) for n in ("vibe", "vibe-app"))
                 if p in ours and os.path.isfile(p)), None)


def _app_info(app: str | None) -> dict | None:
    if not app:
        return None
    version = _answer("version", app, [app, "--version"]).split(" ")[-1]
    try:
        size = os.path.getsize(app)
    except OSError:
        return None
    return {"command": os.path.basename(app), "version": version, "bytes": size}


def _account(gh: str | None) -> str | None:
    # gh reads this from its own settings: nothing is sent, and the token is not touched
    if not gh:
        return None
    return _answer("account", _in_home(".config/gh/hosts.yml"), [gh, "config", "get", "-h", "github.com", "user"]) or None


def _folder() -> str:
    """Where Vibe puts clones: its own setting, else ~/Vibe."""
    try:
        with open(_in_home(".config/vibe/config.json")) as f:
            folder = json.load(f).get("folder")
    except (OSError, ValueError, AttributeError):
        folder = None
    return folder if isinstance(folder, str) and folder else DEFAULT_FOLDER


def _full(folder: str) -> str:
    return HOME + folder[1:] if folder == "~" or folder.startswith("~/") else folder


def check_folder(folder) -> str:
    """The full path of a folder the page asked for. Only a folder inside the user's home is accepted."""
    if not isinstance(folder, str) or not folder.strip():
        raise VibeAppError("give a folder, such as ~/Vibe")
    folder = folder.strip()
    if len(folder) > 1000 or not folder.isprintable():
        raise VibeAppError("that folder name has characters that can't be used")
    path = _full(folder)
    if not os.path.isabs(path) or ".." in path.split("/"):
        raise VibeAppError("write the whole path, such as ~/Vibe")
    path = os.path.normpath(path)
    # also where links lead: ~/link may point outside the home folder
    for home, p in ((HOME, path), (os.path.realpath(HOME), os.path.realpath(path))):
        if not p.startswith(home + "/"):
            raise VibeAppError("the folder must be inside your home folder")
    if os.path.lexists(path) and not os.path.isdir(path):
        raise VibeAppError(f"{_tilde(path)} is a file, not a folder")
    return path


def _setup_state() -> str:
    global _setup_proc
    try:
        with open(_data("setup.status")) as f:
            state = f.read(20).strip()
        age = time.time() - os.path.getmtime(_data("setup.status"))
    except (OSError, ValueError):
        return "idle"
    if state == "running":
        # the terminal never started: the installer can't report anything, so don't leave the page locked
        proc = _setup_proc
        if proc is not None and proc.poll() not in (None, 0):
            _write_status("failed")
            _setup_proc = None
            return "failed"
        if age > STALE_AFTER:
            return "idle"
    return state if state in ("running", "ok", "failed") else "idle"


def _write_status(state: str) -> None:
    # the installer runs as the user and must be able to overwrite it
    user_files.write(_data("setup.status"), state + "\n", target_user.ACCOUNT.pw_uid)


def status() -> dict:
    app, gh, folder = _app(), _which("gh"), _folder()
    return {
        "folder": folder,
        "folder_exists": os.path.isdir(_full(folder)),
        "folder_icon": any(os.path.isfile(_in_home(".local/share", p)) for p in
                           ("icons/hicolor/scalable/places/folder-vibe.svg", "folio/plugins/vibe/places")),
        "file_managers": [label for command, label in FILE_MANAGERS if _which(command)],
        "git": bool(_which("git")),
        "gh": bool(gh),
        "account": _account(gh),
        "app": _app_info(app),
        "source": os.path.isdir(_in_home("Documents/vibe")),
        "setup": _setup_state(),
        "log_tail": _lines(_data("install.log"))[-LOG_LINES:],
    }


def _wrapper(folder: str, folder_icon: bool, source: bool) -> str:
    """The shell run in the terminal. Always leaves ok/failed in the status file: pipefail makes a
    failed `curl | bash` count, and a trap makes closing the terminal mid-run count too."""
    flags = " ".join(["--folder", shlex.quote(folder), *([] if folder_icon else ["--no-folder-icon"]),
                      *(["--source"] if source else [])])
    st, local = shlex.quote(_data("setup.status")), shlex.quote(_in_home("Documents/vibe/install.sh"))
    return (
        f"trap 'echo failed > {st}' HUP TERM; set -o pipefail; "
        f"if [ -x {local} ]; then {local} {flags}; "
        f"else curl -fsSL {SETUP_URL} | bash -s -- {flags}; fi; rc=$?; "
        f"[ \"$(cat {st} 2>/dev/null)\" = running ] && {{ [ $rc -eq 0 ] && echo ok > {st} || echo failed > {st}; }}; "
        "echo; read -rp 'Press Enter to close. '"
    )


def _in_user_manager(cmd: list[str]) -> list[str]:
    """`cmd`, started by the user's own systemd when there is one. Started from here it would belong to
    coolpilot.service: restarting CoolPilot would close Vibe and everything opened from it, and it would not
    know the desktop (XDG_CURRENT_DESKTOP, Hyprland's socket). KillMode: closing Vibe leaves what it opened."""
    private = f"/run/user/{target_user.ACCOUNT.pw_uid}/systemd/private"
    if not (shutil.which("systemd-run") and os.path.exists(private)):
        return cmd
    env = [f"--setenv={k}={v}" for k, v in target_user.session_env().items()]
    # systemd fills in $NAME inside arguments; $$ is a plain $
    return ["systemd-run", "--user", "--quiet", "--collect", "--wait", "--property=KillMode=process", *env, "--",
            *(a.replace("$", "$$") for a in cmd)]


def _launch(cmd: list[str]) -> subprocess.Popen:
    return subprocess.Popen(target_user.as_user(_in_user_manager(cmd)), stdin=subprocess.DEVNULL,
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True, cwd="/")


def _has_session() -> bool:
    env = target_user.session_env()
    return bool(env.get("WAYLAND_DISPLAY") or env.get("DISPLAY"))


def start_setup(folder, folder_icon: bool, source: bool) -> dict:
    global _setup_proc
    path = check_folder(folder)
    with _lock:
        if _setup_state() == "running":
            raise VibeAppError("a setup is already running")
        if not _has_session():
            raise VibeAppError("no logged-in desktop session to open a terminal in")
        _write_status("running")
        try:
            _setup_proc = _launch(["xdg-terminal-exec", "bash", "-lc", _wrapper(path, folder_icon, source)])
        except OSError as e:
            _write_status("failed")
            raise VibeAppError(f"could not open a terminal: {e}") from e
    return status()


def open_app() -> dict:
    app = _app()
    if not app:
        raise VibeAppError("Vibe is not installed: run Set up first")
    if not _has_session():
        raise VibeAppError("no logged-in desktop session")
    try:
        _launch([app])
    except OSError as e:
        raise VibeAppError(f"could not start Vibe: {e}") from e
    return {"ok": True}


def remove() -> dict:
    """Run Vibe's own uninstaller as the user. It removes only the files its installer listed: the Vibe
    folder and every project stay."""
    script = _data("uninstall.sh")
    with _lock:
        if _setup_state() == "running":
            raise VibeAppError("a setup is running: wait until it is done")
        if not _app() or not os.path.isfile(script):
            raise VibeAppError("Vibe is not installed")
        try:
            r = _run_as_user(["bash", script], timeout=60)
        except (OSError, subprocess.TimeoutExpired) as e:
            raise VibeAppError(f"the uninstaller did not finish: {e}") from e
        if r.returncode != 0:
            raise VibeAppError("the uninstaller failed: " + ((r.stderr or r.stdout).strip()[-300:] or f"exit code {r.returncode}"))
    return status()
