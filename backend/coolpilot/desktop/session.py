"""Reach from the root backend into a logged-in user's desktop session.

Shared by the desktop alerts, the wipe helper and every module in this folder:
the backend runs as root, but notifications and compositor/DE IPC
(hyprctl, swaymsg, gsettings, ...) only work inside the target user's own
session (its D-Bus bus, its compositor socket), addressed through
/run/user/<uid>.
"""
from __future__ import annotations

import os
import pwd
import subprocess

RUN_USER = os.environ.get("COOLPILOT_RUN_USER", "/run/user")
HOME_OVERRIDE = os.environ.get("COOLPILOT_SESSION_HOME")   # tests: the home of every session user, so nothing reaches the real one
UID_MIN = 1000


def home(uid: int) -> str | None:
    """The home folder of uid (COOLPILOT_SESSION_HOME replaces it, for tests)."""
    if HOME_OVERRIDE:
        return HOME_OVERRIDE
    try:
        return pwd.getpwuid(uid).pw_dir
    except KeyError:
        return None


def sessions() -> list[tuple[int, str]]:
    """(uid, runtime dir) of every logged-in user with a session bus."""
    me = os.geteuid()
    out = []
    try:
        names = sorted(os.listdir(RUN_USER))
    except OSError:
        return []
    for name in names:
        if not name.isdigit():
            continue
        uid = int(name)
        # root: every real user (not gdm/sddm greeters); a normal user: only themselves
        if (uid >= UID_MIN if me == 0 else uid == me) and os.path.exists(os.path.join(RUN_USER, name, "bus")):
            out.append((uid, os.path.join(RUN_USER, name)))
    return out


def process_env(uid: int, names: tuple | None, having: str | None = None) -> dict | None:
    """The environment of the first of uid's programs called one of `names` (None: any program) that has the
    variable `having`. That's where a session keeps its DISPLAY and XAUTHORITY. None if there is no such program."""
    proc = os.path.join(os.environ.get("COOLPILOT_SYSFS_ROOT", "/"), "proc")   # the tests' fake tree has its own
    for pid in sorted(filter(str.isdigit, os.listdir(proc)), key=int):
        try:
            if os.stat(f"{proc}/{pid}").st_uid != uid:
                continue
            with open(f"{proc}/{pid}/comm") as f:
                if names is not None and f.read().strip() not in names:
                    continue
            with open(f"{proc}/{pid}/environ", errors="replace") as f:
                env = dict(v.split("=", 1) for v in f.read().split("\0") if "=" in v)
        except OSError:
            continue
        if having is None or env.get(having):
            return env
    return None


def run_as_user(uid: int, rundir: str, cmd: list[str], extra_env: dict | None = None,
                 timeout: float = 5, wait: bool = True) -> subprocess.CompletedProcess | None:
    """Run cmd inside uid's session (its XDG_RUNTIME_DIR/D-Bus bus), as that user
    when we're root. Returns None if the uid/home can't be resolved or the
    command can't be started.

    wait=False launches a detached, long-lived process (e.g. a daemon) instead
    of waiting for it to exit - there's nothing meaningful to capture, so this
    always returns None on success too."""
    try:
        gid = pwd.getpwuid(uid).pw_gid
    except KeyError:
        return None
    home_dir = home(uid)
    if home_dir is None:
        return None
    env = {"PATH": os.environ.get("PATH", "/usr/local/bin:/usr/bin:/bin"), "HOME": home_dir,
           "XDG_RUNTIME_DIR": rundir, "DBUS_SESSION_BUS_ADDRESS": f"unix:path={rundir}/bus"}
    if extra_env:
        env.update(extra_env)
    as_user = {"user": uid, "group": gid, "extra_groups": []} if os.geteuid() == 0 and uid != 0 else {}
    if not wait:
        try:
            subprocess.Popen(cmd, env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                             start_new_session=True, **as_user)
        except OSError:
            pass
        return None
    try:
        return subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=timeout, **as_user)
    except (OSError, subprocess.SubprocessError):
        return None
