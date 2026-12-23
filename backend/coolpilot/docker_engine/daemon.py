"""The Docker service itself: running or not, and whether it starts at boot (systemd or OpenRC)."""
from __future__ import annotations

import shutil
import subprocess

from .connection import DockerError

ACTIONS = ("start", "stop", "enable", "disable")


def _run(cmd, timeout=30):
    return subprocess.run(cmd, capture_output=True, text=True, timeout=timeout)


def _init_system():
    if shutil.which("systemctl"):
        return "systemd"
    if shutil.which("rc-service"):
        return "openrc"
    return None


def state() -> dict:
    init = _init_system()
    if init == "systemd":
        def q(verb, unit):
            return _run(["systemctl", verb, unit], 5).stdout.strip()
        running = q("is-active", "docker") == "active"
        socket_active = q("is-active", "docker.socket") == "active"
        # "enabled" = comes up at boot (service itself, or via socket activation)
        enabled = any(q("is-enabled", u) == "enabled" for u in ("docker", "docker.socket"))
    elif init == "openrc":
        running = "started" in _run(["rc-service", "docker", "status"], 5).stdout
        socket_active = False
        enabled = "docker" in _run(["rc-update", "show", "default"], 5).stdout
    else:
        running = socket_active = enabled = False
    return {"running": running, "socket_active": socket_active,
            "enabled": enabled, "init": init}


def control(action: str) -> None:
    """start/stop act now; enable/disable control start-at-boot.

    docker.socket is handled alongside docker.service: left enabled, any
    `docker` call after boot would socket-activate the daemon again; left
    running, stopping the service would be undone immediately.
    """
    init = _init_system()
    if init is None:
        raise DockerError("No supported init system found")
    if init == "systemd":
        cmds = {
            "start": [["systemctl", "start", "docker.socket"], ["systemctl", "start", "docker"]],
            "stop": [["systemctl", "stop", "docker"], ["systemctl", "stop", "docker.socket"]],
            "enable": [["systemctl", "enable", "docker"], ["systemctl", "enable", "docker.socket"]],
            "disable": [["systemctl", "disable", "docker"], ["systemctl", "disable", "docker.socket"]],
        }[action]
    else:
        cmds = {
            "start": [["rc-service", "docker", "start"]],
            "stop": [["rc-service", "docker", "stop"]],
            "enable": [["rc-update", "add", "docker", "default"]],
            "disable": [["rc-update", "del", "docker", "default"]],
        }[action]
    # docker.socket is best-effort (some distros have no such unit); the
    # docker service itself must succeed.
    for cmd in cmds:
        optional = cmd[-1] == "docker.socket"
        try:
            r = _run(cmd)
        except Exception as e:
            if optional:
                continue
            raise DockerError(f"Docker {action} failed: {e}")
        if r.returncode != 0 and not optional:
            raise DockerError(f"Docker {action} failed: {(r.stderr or r.stdout).strip()}")
