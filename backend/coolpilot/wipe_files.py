"""Wipe files page: talks to the coolpilot-wipe helper.

The backend runs as root, but wiping must not. The helper is started as the
logged-in desktop user, so it can only touch what that user could delete, it
keeps the user's own idea of "home" and "the system drive", and the page can't
turn the root service into a way to wipe system files. It speaks JSON lines:
one command per line in, one event per line out.

The page can't name a path to wipe. It adds paths to a list, the helper reviews
them (and says how sure a wipe could be), and a wipe works on that reviewed list.
"""
from __future__ import annotations

import json
import os
import pwd
import subprocess
import threading
import time

from .desktop import sessions

HELPER_NAMES = ("coolpilot-wipe",)
HELPER_DIRS = (
    "/usr/local/libexec/coolpilot", "/usr/libexec/coolpilot", "/opt/coolpilot/libexec",
    os.path.join(os.path.dirname(__file__), "..", "..", "wipe", "build"),
)
MAX_PATHS = 500
REQUEST_TIMEOUT = 20


class WipeError(RuntimeError):
    pass


def find_helper() -> str | None:
    override = os.environ.get("COOLPILOT_WIPE_HELPER")
    if override:
        return override if os.access(override, os.X_OK) else None
    for d in HELPER_DIRS:
        for n in HELPER_NAMES:
            p = os.path.normpath(os.path.join(d, n))
            if os.access(p, os.X_OK):
                return p
    return None


def _desktop_user() -> tuple[int, str] | None:
    """(uid, runtime dir) of the user the helper runs as: the first logged-in desktop user,
    or ourselves when we aren't root (a development run)."""
    found = sessions()
    if found:
        return found[0]
    if os.geteuid() != 0:
        return os.geteuid(), os.environ.get("XDG_RUNTIME_DIR", f"/run/user/{os.geteuid()}")
    return None


def _clean_paths(paths) -> list[str]:
    if not isinstance(paths, list) or not paths:
        raise WipeError("paths must be a list of file or folder paths")
    if len(paths) > MAX_PATHS:
        raise WipeError(f"at most {MAX_PATHS} items at a time")
    out = []
    for p in paths:
        if not isinstance(p, str) or not p.startswith("/") or "\0" in p or len(p) > 4096:
            raise WipeError("every path must be an absolute path")
        out.append(p)
    return out


class WipeService:
    def __init__(self) -> None:
        self._lock = threading.RLock()
        self._proc: subprocess.Popen | None = None
        self._user = ""
        self.find: dict | None = None   # the last "find deleted files" scan; kept across lists
        self._reset()
        self._replies: dict[int, dict] = {}
        self._waiters: dict[int, threading.Event] = {}
        self._req = 0

    # ------------------------------------------------------------ state
    def _reset(self) -> None:
        self.state = "review"       # review | wiping | done
        self.job = "files"          # files | space
        self.items: list[dict] = []
        self.results: dict[int, dict] = {}
        self.notice: dict | None = None
        self.progress: dict = {}
        self.stopping = False
        self.space: dict | None = None
        self.space_drive = ""
        self.error: str | None = None
        self._speed = 0.0
        self._speed_t = 0.0
        self._speed_b = 0
        self._started = 0.0
        self._ended = 0.0

    def _item(self, id_: int) -> dict | None:
        return next((i for i in self.items if i["id"] == id_), None)

    def _on_event(self, ev: dict) -> None:
        kind = ev.get("event")
        with self._lock:
            if kind == "added":
                self.notice, self.error = None, None
                self.items.append({"id": ev["id"], "path": ev["path"], "scanning": True})
            elif kind == "scanned":
                for i, it in enumerate(self.items):
                    if it["id"] == ev["id"]:
                        self.items[i] = dict(ev["item"], scanning=False)
            elif kind == "removed":
                self.items = [i for i in self.items if i["id"] != ev["id"]]
            elif kind == "cleared":
                self._reset()
            elif kind == "notice":
                self.notice = {"kind": ev.get("kind"), "path": ev.get("path")}
            elif kind == "state":
                if ev.get("state") == "wiping":
                    self.state, self.job = "wiping", ev["job"]
                    self.progress, self.stopping, self.space, self.error = {}, False, None, None
                    self._speed = 0.0
                    self._speed_t, self._speed_b = time.time(), 0
                    self._started = time.time()
            elif kind == "progress":
                self._progress(ev)
            elif kind == "wiped":
                self.results = {r["id"]: r for r in ev["results"]}
                self.state, self.stopping, self._ended = "done", False, time.time()
            elif kind == "spaceDone":
                self.space = ev
                self.state, self.job, self.stopping, self._ended = "done", "space", False, time.time()
                self.progress["bytesDone"] = ev.get("written", 0)
            elif kind == "finding":
                self.find = {"state": "running", "path": ev.get("path")}
            elif kind == "found":
                self.find = dict(ev.get("result") or {}, state="done", path=ev.get("path"))
            elif kind == "error" and ev.get("req") is None:
                self.error = ev.get("message")
            req = ev.get("req")
            if req is not None and req in self._waiters:
                self._replies[req] = ev
                self._waiters[req].set()

    def _progress(self, ev: dict) -> None:
        now = time.time()
        if now - self._speed_t >= 1.0:
            latest = (ev["bytesDone"] - self._speed_b) / (now - self._speed_t)
            self._speed = self._speed * 0.7 + latest * 0.3 if self._speed > 0 else latest
            self._speed_t, self._speed_b = now, ev["bytesDone"]
        self.progress = {k: ev[k] for k in ("path", "bytesDone", "bytesTotal", "filesDone", "filesTotal")}

    # ------------------------------------------------------------ the helper process
    def _read(self, proc: subprocess.Popen) -> None:
        try:
            for line in proc.stdout:  # type: ignore[union-attr]
                try:
                    ev = json.loads(line)
                except ValueError:
                    continue
                if isinstance(ev, dict):
                    self._on_event(ev)
        except (OSError, ValueError):
            pass
        proc.wait()
        with self._lock:
            if self._proc is proc:
                self._proc = None
                if self.find and self.find.get("state") == "running":
                    self.find = {"state": "done", "path": self.find.get("path"), "files": [], "total": 0, "truncated": False,
                                 "error": "The wipe helper stopped before the scan finished."}
                if self.state == "wiping":
                    # The helper cleans up when asked to stop, but not when it is killed.
                    self.state, self.stopping = "done", False
                    self.error = "The wipe helper stopped before it finished. Check the leftover banner for a full drive."
                for w in self._waiters.values():
                    w.set()

    def _ensure(self) -> subprocess.Popen:
        with self._lock:
            if self._proc and self._proc.poll() is None:
                return self._proc
            helper = find_helper()
            if not helper:
                raise WipeError("The wipe helper (coolpilot-wipe) isn't installed")
            who = _desktop_user()
            if not who:
                raise WipeError("Nobody is logged in to a desktop session, so there is no user to wipe files as")
            uid = who[0]
            try:
                pw = pwd.getpwuid(uid)
            except KeyError as e:
                raise WipeError("The desktop user can't be looked up") from e
            env = {"PATH": "/usr/local/bin:/usr/bin:/bin", "HOME": pw.pw_dir, "LANG": "C.UTF-8",
                   "XDG_RUNTIME_DIR": who[1]}
            # Only for tests, which name the drives to look in so that they never read the real ones.
            if "COOLPILOT_WIPE_TRASH_TOPS" in os.environ:
                env["COOLPILOT_WIPE_TRASH_TOPS"] = os.environ["COOLPILOT_WIPE_TRASH_TOPS"]
            as_user = {"user": uid, "group": pw.pw_gid, "extra_groups": []} if os.geteuid() == 0 else {}
            try:
                proc = subprocess.Popen([helper, "worker"], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                        stderr=subprocess.DEVNULL, text=True, bufsize=1, env=env,
                                        cwd=pw.pw_dir, start_new_session=True, **as_user)
            except OSError as e:
                raise WipeError(f"The wipe helper can't start: {e.strerror or e}") from e
            self._proc, self._user = proc, pw.pw_name
            self._reset()
            threading.Thread(target=self._read, args=(proc,), daemon=True, name="wipe-reader").start()
            return proc

    def _send(self, command: dict) -> None:
        proc = self._ensure()
        try:
            with self._lock:
                proc.stdin.write(json.dumps(command) + "\n")  # type: ignore[union-attr]
                proc.stdin.flush()  # type: ignore[union-attr]
        except (OSError, ValueError) as e:
            raise WipeError("The wipe helper stopped answering") from e

    def _ask(self, command: dict) -> dict:
        with self._lock:
            self._req += 1
            req = self._req
            ev = threading.Event()
            self._waiters[req] = ev
        try:
            self._send(dict(command, req=req))
            if not ev.wait(REQUEST_TIMEOUT):
                raise WipeError("The wipe helper took too long to answer")
            with self._lock:
                reply = self._replies.pop(req, None)
            if reply is None:
                raise WipeError("The wipe helper stopped answering")
            if reply.get("event") == "error":
                raise WipeError(reply.get("message", "the helper refused"))
            return reply
        finally:
            with self._lock:
                self._waiters.pop(req, None)
                self._replies.pop(req, None)

    def shutdown(self) -> None:
        """Closing its input makes the helper stop what it runs, clean up and exit."""
        with self._lock:
            proc = self._proc
        if proc and proc.poll() is None:
            try:
                proc.stdin.close()  # type: ignore[union-attr]
                proc.wait(timeout=30)
            except (OSError, subprocess.SubprocessError):
                proc.terminate()

    # ------------------------------------------------------------ the page's calls
    def status(self) -> dict:
        helper = find_helper()
        with self._lock:
            items = list(self.items)
            ready = (self.state == "review" and items and not any(i.get("scanning") for i in items)
                     and any(not i.get("blocked") for i in items))
            progress = dict(self.progress)
            if progress:
                progress["speed"] = self._speed
                end = self._ended if self.state == "done" else time.time()
                progress["elapsed"] = max(0.0, end - self._started)
            return {
                "available": bool(helper), "user": self._user,
                "state": self.state, "job": self.job, "items": items,
                "scanning": sum(1 for i in items if i.get("scanning")), "ready": bool(ready),
                "notice": self.notice, "progress": progress, "stopping": self.stopping,
                "results": list(self.results.values()), "space": self.space, "error": self.error, "find": self.find,
            }

    def add(self, paths) -> dict:
        paths = _clean_paths(paths)
        self._ensure()
        with self._lock:
            if self.state == "wiping":
                raise WipeError("A wipe is running")
            if self.state == "done":
                self._send({"cmd": "clear"})
                self._reset()
        self._send({"cmd": "add", "paths": paths})
        return {"ok": True}

    def remove(self, id_) -> dict:
        if not isinstance(id_, int) or isinstance(id_, bool):
            raise WipeError("id must be a number")
        with self._lock:
            if self.state != "review":
                raise WipeError("The list can't change now")
        self._send({"cmd": "remove", "id": id_})
        return {"ok": True}

    def clear(self) -> dict:
        with self._lock:
            if self.state == "wiping":
                raise WipeError("A wipe is running")
        self._send({"cmd": "clear"})
        return {"ok": True}

    def wipe(self, clear_read_only) -> dict:
        if not isinstance(clear_read_only, bool):
            raise WipeError("clear_read_only must be true or false")
        with self._lock:
            if self.state != "review" or not self.status()["ready"]:
                raise WipeError("The list isn't ready to wipe")
        self._send({"cmd": "wipe", "clearReadOnly": clear_read_only})
        return {"ok": True}

    def stop(self) -> dict:
        with self._lock:
            if self.state != "wiping":
                return {"ok": True}
            self.stopping = True
        self._send({"cmd": "stop"})
        return {"ok": True}

    def drives(self) -> dict:
        return {"drives": self._ask({"cmd": "drives"})["drives"]}

    def start_space(self, folder) -> dict:
        if not isinstance(folder, str) or not folder.startswith("/"):
            raise WipeError("folder must be one of the drives' folders")
        with self._lock:
            if self.state == "wiping":
                raise WipeError("A wipe is running")
            if self.state == "done":
                self._send({"cmd": "clear"})
                self._reset()
        self._send({"cmd": "space", "folder": folder})
        return {"ok": True}

    def leftovers(self) -> dict:
        return {"items": self._ask({"cmd": "leftovers"})["items"]}

    def remove_leftovers(self) -> dict:
        return {"items": self._ask({"cmd": "removeLeftovers"})["items"]}

    def find_deleted(self, path) -> dict:
        """A read-only scan of a disk image (or a drive this user may read) for deleted files that may still be there.
        The helper runs The Sleuth Kit's fls and icat, which only read. Nothing is wiped, and the page learns the
        answer from status()["find"]."""
        if not isinstance(path, str) or not path.startswith("/") or "\0" in path or len(path) > 4096:
            raise WipeError("path must be the full path of a disk image")
        with self._lock:
            if self.find and self.find.get("state") == "running":
                raise WipeError("A scan is already running")
        self._send({"cmd": "find", "path": path})
        return {"ok": True}

    def trash(self) -> dict:
        """What is in the user's own trash folders. The helper looks; nothing here touches a file."""
        reply = self._ask({"cmd": "trash"})
        return {"items": reply.get("items", []), "truncated": bool(reply.get("truncated"))}

    def browse(self, path: str) -> dict:
        if not isinstance(path, str) or "\0" in path or len(path) > 4096 or (path and not path.startswith("/")):
            raise WipeError("path must be an absolute path")
        reply = self._ask({"cmd": "browse", "path": path})
        if reply.get("error"):
            raise WipeError(reply["error"])
        reply.pop("event", None)
        reply.pop("req", None)
        return reply


service = WipeService()
