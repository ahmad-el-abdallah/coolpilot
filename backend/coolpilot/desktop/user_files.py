"""Write files in the desktop user's home without leaving them owned by root.

The backend runs as root, so anything it creates in ~/.config would belong to
root and the user couldn't edit it. Every write here hands the file (and any
folder made for it) to the user.
"""
from __future__ import annotations

import os
import pwd
import shutil
import time


def _give(path: str, uid: int) -> None:
    if os.geteuid() != 0:
        return
    try:
        # never through a symlink: it could point at a file that isn't the user's
        os.chown(path, uid, pwd.getpwuid(uid).pw_gid, follow_symlinks=False)
    except (OSError, KeyError):
        pass


def write(path: str, text: str, uid: int) -> None:
    folder = os.path.dirname(path)
    missing = []
    while folder and not os.path.exists(folder):
        missing.append(folder)
        folder = os.path.dirname(folder)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    for d in reversed(missing):
        _give(d, uid)
    with open(path, "w") as f:
        f.write(text)
    _give(path, uid)


def back_up(path: str, uid: int) -> str:
    """Copy `path` next to itself, with the time in the name -> the copy's path."""
    copy = f"{path}.bak.{int(time.time())}"
    shutil.copy2(path, copy)
    _give(copy, uid)
    return copy
