"""The desktop user this CoolPilot was installed for, and how to run a command as them.

session.py finds whoever is logged in right now; this is the one fixed user
(COOLPILOT_USER, set by the installer) who owns ~/crashdiag and ~/omo-agent.
"""
from __future__ import annotations

import glob
import os
import pwd
import subprocess

USER = os.environ.get("COOLPILOT_USER") or os.environ.get("SUDO_USER") or pwd.getpwuid(os.getuid()).pw_name
ACCOUNT = pwd.getpwnam(USER)
HOME = ACCOUNT.pw_dir

SESSION_VARS = ("DISPLAY", "WAYLAND_DISPLAY", "XAUTHORITY", "DBUS_SESSION_BUS_ADDRESS")


def session_env() -> dict[str, str]:
    """Display variables of the user's desktop session, whatever it is (GNOME,
    KDE, Hyprland, Sway, X11...). Desktops export them to the user's systemd
    manager; fall back to looking at the Wayland / X11 sockets."""
    runtime = f"/run/user/{ACCOUNT.pw_uid}"
    env: dict[str, str] = {}
    base = ["runuser", "-u", USER, "--"] if os.getuid() == 0 else []
    try:
        out = subprocess.run([*base, "env", f"XDG_RUNTIME_DIR={runtime}", "systemctl", "--user",
                              "show-environment"], capture_output=True, text=True, timeout=5).stdout
        for line in out.splitlines():
            k, _, v = line.partition("=")
            if k in SESSION_VARS and v:
                env[k] = v
    except (OSError, subprocess.TimeoutExpired):
        pass
    if "WAYLAND_DISPLAY" not in env:
        socks = [x for x in sorted(glob.glob(f"{runtime}/wayland-[0-9]*")) if not x.endswith(".lock")]
        if socks:
            env["WAYLAND_DISPLAY"] = os.path.basename(socks[0])
    if "DISPLAY" not in env:
        xs = sorted(glob.glob("/tmp/.X11-unix/X[0-9]*"))
        if xs:
            env["DISPLAY"] = ":" + os.path.basename(xs[0])[1:]
    if "DBUS_SESSION_BUS_ADDRESS" not in env and os.path.exists(f"{runtime}/bus"):
        env["DBUS_SESSION_BUS_ADDRESS"] = f"unix:path={runtime}/bus"
    for var, override in (("DISPLAY", "COOLPILOT_DISPLAY"), ("WAYLAND_DISPLAY", "COOLPILOT_WAYLAND_DISPLAY")):
        if os.environ.get(override):
            env[var] = os.environ[override]
    return env


def as_user(args: list[str]) -> list[str]:
    env = [f"HOME={HOME}", f"USER={USER}", f"LOGNAME={USER}", f"XDG_RUNTIME_DIR=/run/user/{ACCOUNT.pw_uid}",
           "PATH=/usr/local/bin:/usr/bin:/bin", *(f"{k}={v}" for k, v in session_env().items())]
    if os.getuid() == 0:
        return ["runuser", "-u", USER, "--", "env", *env, *args]
    return ["env", *env, *args]
