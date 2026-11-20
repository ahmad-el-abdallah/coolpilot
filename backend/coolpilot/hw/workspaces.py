"""Hyprland workspace switch / move-window, in-app.

Hyprland-only (Omarchy), same as monitors.py - no Sway/GNOME/KDE/X11 branch.
Nothing is persisted here: switching workspaces and moving windows are live
`hyprctl dispatch` calls only, unlike monitor arrangement. Ten fixed slots
(Omarchy's default tiling.lua binds 1-10) are always returned, not just
whatever `hyprctl workspaces` has lazily created, so a window can be dragged
into a currently-empty slot.
"""
from __future__ import annotations

import glob
import json
import os
import re

from ..desktop import run_as_user, sessions

SLOTS = tuple(range(1, 11))
ADDR_RE = re.compile(r"^0x[0-9a-fA-F]+$")


class WorkspaceError(ValueError):
    pass


def _signature(rundir: str) -> str | None:
    sigs = glob.glob(os.path.join(rundir, "hypr", "*"))
    return os.path.basename(sigs[0]) if sigs else None


def _session() -> tuple[int, str] | None:
    for uid, rundir in sessions():
        if _signature(rundir):
            return uid, rundir
    return None


def _hyprctl(uid: int, rundir: str, args: list[str]):
    sig = _signature(rundir)
    if not sig:
        return None
    return run_as_user(uid, rundir, ["hyprctl", *args], extra_env={"HYPRLAND_INSTANCE_SIGNATURE": sig})


def _json(uid: int, rundir: str, args: list[str]):
    r = _hyprctl(uid, rundir, ["-j", *args])
    if not r or r.returncode != 0:
        return None
    try:
        return json.loads(r.stdout)
    except (ValueError, TypeError):
        return None


def describe() -> dict:
    found = _session()
    if not found:
        return {"available": False, "workspaces": []}
    uid, rundir = found
    workspaces = {w["id"]: w for w in (_json(uid, rundir, ["workspaces"]) or []) if "id" in w}
    clients = _json(uid, rundir, ["clients"]) or []
    monitors = _json(uid, rundir, ["monitors"]) or []
    active_id = next((m.get("activeWorkspace", {}).get("id") for m in monitors if m.get("focused")), None)

    out = []
    for n in SLOTS:
        ws = workspaces.get(n)
        windows = [{"address": c.get("address"), "title": c.get("title") or c.get("class") or "",
                    "class": c.get("class"), "floating": bool(c.get("floating"))}
                   for c in clients if (c.get("workspace") or {}).get("id") == n]
        out.append({"id": n, "monitor": ws.get("monitor") if ws else None,
                    "active": n == active_id, "windows": windows})
    return {"available": True, "workspaces": out}


def switch(workspace: int) -> dict:
    if workspace not in SLOTS:
        raise WorkspaceError(f"workspace must be 1-{SLOTS[-1]}")
    found = _session()
    if not found:
        raise WorkspaceError("no Hyprland session found")
    uid, rundir = found
    # this Hyprland version's `dispatch` CLI takes a Lua expression, not the
    # classic comma-separated dispatcher/args form - confirmed live on this
    # machine (hl.dsp.focus is what Omarchy's own workspace keybinds call)
    r = _hyprctl(uid, rundir, ["dispatch", f'hl.dsp.focus({{workspace="{workspace}"}})'])
    if not r or r.returncode != 0:
        raise WorkspaceError("hyprctl dispatch failed")
    return describe()


def move(address: str, workspace: int, follow: bool = False) -> dict:
    if workspace not in SLOTS:
        raise WorkspaceError(f"workspace must be 1-{SLOTS[-1]}")
    if not isinstance(address, str) or not ADDR_RE.match(address):
        raise WorkspaceError("invalid window address")
    found = _session()
    if not found:
        raise WorkspaceError("no Hyprland session found")
    uid, rundir = found
    # window = "address:<addr>" is the selector - a bare address= field is
    # silently ignored (confirmed live: it fell back to acting on the
    # currently focused window instead of raising an error)
    lua_follow = "true" if follow else "false"
    expr = f'hl.dsp.window.move({{workspace="{workspace}", follow={lua_follow}, window="address:{address}"}})'
    r = _hyprctl(uid, rundir, ["dispatch", expr])
    if not r or r.returncode != 0:
        raise WorkspaceError("hyprctl dispatch failed")
    return describe()
