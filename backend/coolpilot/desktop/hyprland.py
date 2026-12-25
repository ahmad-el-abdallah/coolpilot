"""Find the user's running Hyprland and talk to it with hyprctl.

Shared by every Hyprland feature in this folder. Callers go through the
`session` module (not names imported from it), so tests can replace
session.sessions / session.run_as_user in one place.
"""
from __future__ import annotations

import glob
import os

from . import session


def signature(rundir: str) -> str | None:
    """hyprctl won't find the running instance without this - it doesn't infer
    it from $XDG_RUNTIME_DIR/hypr/ alone, even when there's only one."""
    sigs = sorted(glob.glob(os.path.join(rundir, "hypr", "*")), key=os.path.getmtime, reverse=True)
    # a crashed Hyprland leaves its folder behind: prefer one that is still running
    return os.path.basename(next(filter(_running, sigs), sigs[0])) if sigs else None


def wayland_display(rundir: str) -> str | None:
    """The Wayland socket of the running Hyprland: the second line of its lock file."""
    try:
        with open(os.path.join(rundir, "hypr", signature(rundir) or "", "hyprland.lock")) as f:
            return f.read().split("\n")[1].strip() or None
    except (OSError, IndexError):
        return None


def _running(folder: str) -> bool:
    try:
        with open(os.path.join(folder, "hyprland.lock")) as f:
            return os.path.isdir(f"/proc/{int(f.readline())}")
    except (OSError, ValueError):
        return False


def find_session() -> tuple[int, str] | None:
    """(uid, runtime dir) of the first logged-in user running Hyprland."""
    for uid, rundir in session.sessions():
        if signature(rundir):
            return uid, rundir
    return None


def hyprctl(uid: int, rundir: str, args: list[str]):
    sig = signature(rundir)
    if not sig:
        return None
    return session.run_as_user(uid, rundir, ["hyprctl", *args], extra_env={"HYPRLAND_INSTANCE_SIGNATURE": sig})
