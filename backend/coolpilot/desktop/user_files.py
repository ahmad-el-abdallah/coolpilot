"""Write files in the desktop user's home without leaving them owned by root, and without root's rights.

The backend runs as root, so anything it creates in ~/.config would belong to
root and the user couldn't edit it. Every write here hands the file (and any
folder made for it) to the user.

Every read, write and copy in the user's home also runs with the user's file rights (`setfsuid`, for this thread only), so a link in the
home that points at a file the user can't touch (/etc/shadow) is refused by the kernel, while one that points at the user's own files
(dotfiles kept in a git folder and linked in) still works.
"""
from __future__ import annotations

import contextlib
import ctypes
import os
import pwd
import shutil
import time


@contextlib.contextmanager
def as_user(uid: int):
    """The thread's file rights are uid's inside the block (not its other rights: the service stays root). A no-op when not root, or for root."""
    if os.geteuid() != 0 or uid == 0:
        yield
        return
    libc = ctypes.CDLL(None, use_errno=True)
    try:
        gid = pwd.getpwuid(uid).pw_gid
    except KeyError:
        raise OSError(2, "no such user")
    old_gid, old_uid = libc.setfsgid(gid), libc.setfsuid(uid)
    try:
        yield
    finally:
        libc.setfsuid(old_uid)
        libc.setfsgid(old_gid)


def _give(path: str, uid: int) -> None:
    if os.geteuid() != 0:
        return
    try:
        # never through a symlink: it could point at a file that isn't the user's
        os.chown(path, uid, pwd.getpwuid(uid).pw_gid, follow_symlinks=False)
    except (OSError, KeyError):
        pass


def read(path: str, uid: int) -> str | None:
    """The text of a file in the user's home, read with the user's rights; None if it can't be read."""
    try:
        with as_user(uid), open(path) as f:
            return f.read()
    except OSError:
        return None


def write(path: str, text: str, uid: int) -> None:
    with as_user(uid):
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


def remove(path: str, uid: int) -> None:
    """Delete a file in the user's home, with the user's rights; a file that is not there is fine."""
    with as_user(uid):
        try:
            os.remove(path)
        except FileNotFoundError:
            pass


def back_up(path: str, uid: int) -> str:
    """Copy `path` next to itself, with the time in the name -> the copy's path."""
    copy = f"{path}.bak.{int(time.time())}"
    with as_user(uid):
        shutil.copy2(path, copy)
        _give(copy, uid)
    return copy
