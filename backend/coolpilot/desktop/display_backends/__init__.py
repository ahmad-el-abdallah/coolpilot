"""One module per kind of desktop, all with the same three things:

    read(s)            -> what is connected and how it is set, one dict per monitor
    apply(s, layout)   -> make it so and, where the desktop doesn't do it itself, save it for the next login
    TRAITS             -> what this desktop does by itself (see Traits)

`s` is a DesktopSession. find() picks the module for whoever is logged in.
"""
from __future__ import annotations

import glob
import os
import shutil
from dataclasses import dataclass, field

from .. import hyprland, session


class DisplayError(ValueError):
    pass


@dataclass
class Traits:
    label: str
    scaled: bool = True          # positions count scaled pixels (X11 counts real ones)
    remembers: bool = False      # restores each set of monitors by itself when one is plugged in or out
    confirms: bool = False       # shows its own "keep these changes?" question
    common_modes: bool = False   # duplicates only between displays that run at the same resolution


@dataclass
class DesktopSession:
    uid: int
    rundir: str
    env: dict = field(default_factory=dict)

    def run(self, cmd: list[str], timeout: float = 10, wait: bool = True):
        return session.run_as_user(self.uid, self.rundir, cmd, extra_env=self.env, timeout=timeout, wait=wait)

    def output(self, cmd: list[str]) -> str | None:
        """What the command printed, or None if it failed."""
        r = self.run(cmd)
        return r.stdout if r and r.returncode == 0 else None


def _wayland(rundir: str) -> dict:
    sockets = sorted(p for p in glob.glob(os.path.join(rundir, "wayland-*")) if not p.endswith(".lock"))
    return {"WAYLAND_DISPLAY": os.path.basename(sockets[0])} if sockets else {}


def find():
    """(module, DesktopSession) for the logged-in user's desktop, or None if there is none we can talk to."""
    from . import gnome_displays, hyprland_displays, kde_displays, sway_displays, x11_displays
    for uid, rundir in session.sessions():
        signature = hyprland.signature(rundir)
        if signature:
            screen = hyprland.wayland_display(rundir)
            return hyprland_displays, DesktopSession(uid, rundir, {"WAYLAND_DISPLAY": screen} if screen else {})
        sway = sorted(glob.glob(os.path.join(rundir, "sway-ipc.*.sock")), key=os.path.getmtime)
        if sway:
            return sway_displays, DesktopSession(uid, rundir, {"SWAYSOCK": sway[-1], **_wayland(rundir)})
        env = session.process_env(uid, ("gnome-shell", "mutter"))
        if env is not None and shutil.which("gdbus"):
            return gnome_displays, DesktopSession(uid, rundir)
        env = session.process_env(uid, ("plasmashell", "kwin_wayland", "kwin_x11"))
        if env is not None and shutil.which("kscreen-doctor"):
            screen = {k: env[k] for k in ("WAYLAND_DISPLAY", "DISPLAY", "XAUTHORITY") if env.get(k)}
            return kde_displays, DesktopSession(uid, rundir, {**_wayland(rundir), **screen})
        if not _wayland(rundir) and shutil.which("xrandr"):  # on Wayland, xrandr only sees a pretend X server
            env = session.process_env(uid, None, having="DISPLAY")
            if env:
                return x11_displays, DesktopSession(uid, rundir, {k: env[k] for k in ("DISPLAY", "XAUTHORITY") if env.get(k)})
    return None
