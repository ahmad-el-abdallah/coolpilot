"""Night Light: Hyprland's own blue-light filter, via the `hyprsunset` daemon.

Hyprland-only (Omarchy), same as monitors.py/workspaces.py - no Sway/GNOME/KDE/X11
branch. Two independent surfaces, unlike monitors.py's single Lua config file:

  - live IPC: `hyprctl hyprsunset <request>` talks to hyprsunset's own socket, not
    Hyprland itself. `temperature <N>` sets it, bare `temperature` (no argument)
    *queries* the current value, `identity` disables the filter. This never touches
    the config file and has no reload/validate step - a value is either accepted
    immediately or the call fails outright (daemon not running).
  - persisted config: ~/.config/hypr/hyprsunset.conf, a plain hyprsunset-native
    format (NOT the Hyprland Lua system monitors.lua/input.lua use) - one or more
    `profile { time = HH:MM; identity = true | temperature = N }` blocks. hyprsunset
    has no reload command: this file is only re-read when the process starts, and
    it keeps auto-firing whatever profiles it loaded at its *own* scheduled times
    regardless of what's been pushed live since - confirmed live that a stale
    in-memory profile re-asserts itself at its own time, overriding a value set
    after startup. So any config write that actually changes the file's content
    forces a restart whenever the daemon is already running (the one operation
    with real side effects, a brief flash) - not just on a schedule change, since
    even a plain permanent-temperature change leaves a stale "00:00" profile
    that would otherwise re-fire at the next midnight.

hyprsunset isn't started by default and isn't aware of CoolPilot's own concept of
"mode" - CoolPilot's own config (config_store.config()["nightlight"]) is the only
source of truth for mode/schedule, replayed via enforce() at boot/resume, same
shape as hw/keyboard_rgb.py (a device CoolPilot can set but not read back). But
enforce() runs as root at boot/resume, before any desktop session necessarily
exists, so it can't be the only thing making this survive a reboot: whenever
mode isn't "off", CoolPilot also adds `o.launch_on_start("hyprsunset")` to
~/.config/hypr/autostart.lua (the documented mechanism, confirmed against
Hyprland's own helpers.lua) so hyprsunset launches itself and loads the
already-persisted config fresh on every subsequent Hyprland start, with no
CoolPilot service involved at all.

hyprsunset loads every `profile{}` block in the file, not just CoolPilot's own
- confirmed live that Omarchy's own shipped default block (a plain `identity`
profile most users never touch) keeps competing with CoolPilot's schedule at
its own time otherwise. So whenever mode isn't "off", any profile block outside
CoolPilot's own marked region gets commented out (backed up first, same as
monitors.py) - left untouched while off, since nothing then depends on sole
control of the file.

Omarchy already ships its own bare on/off toggle (SUPER+CTRL+N, omarchy-toggle-
nightlight) and a shell indicator for hyprsunset - this doesn't conflict with
either, since both ultimately drive the same daemon/file.
"""
from __future__ import annotations

import glob
import os
import pwd
import re
import shutil
import subprocess
import time

from ..tuning import config_store
from . import hyprland, session, user_files

MIN_TEMP, MAX_TEMP = 1000, 6500
TIME_RE = re.compile(r"^([01]\d|2[0-3]):[0-5]\d$")
MODES = ("off", "permanent", "schedule")

DEFAULTS = {
    "mode": "off",
    "permanent_temp": 4000,
    "day_temp": 6500, "day_time": "07:00",
    "night_temp": 4000, "night_time": "20:00",
}

CONF_BEGIN = "# BEGIN COOLPILOT NIGHTLIGHT (managed by CoolPilot - edits only this block) #"
CONF_END = "# END COOLPILOT NIGHTLIGHT #"
AUTOSTART_BEGIN = "-- BEGIN COOLPILOT NIGHTLIGHT (managed by CoolPilot - edits only this block) --"
AUTOSTART_END = "-- END COOLPILOT NIGHTLIGHT --"

RETRY_ATTEMPTS, RETRY_DELAY = 10, 0.2
KILL_WAIT_ATTEMPTS, KILL_WAIT_DELAY = 20, 0.1


class NightLightError(ValueError):
    pass


def _wayland_display(rundir: str) -> str | None:
    for p in sorted(glob.glob(os.path.join(rundir, "wayland-*"))):
        if not p.endswith(".lock"):
            return os.path.basename(p)
    return None


def _conf_path(uid: int) -> str:
    return os.path.join(pwd.getpwuid(uid).pw_dir, ".config", "hypr", "hyprsunset.conf")


def _autostart_path(uid: int) -> str:
    return os.path.join(pwd.getpwuid(uid).pw_dir, ".config", "hypr", "autostart.lua")


def _rewrite_block(text: str, begin: str, end: str, body: str | None) -> str:
    """Replace (or insert, or remove when body is None) CoolPilot's own marked
    block - never touching the rest of the file."""
    pattern = re.compile(re.escape(begin) + r".*?" + re.escape(end) + r"\n?", re.DOTALL)
    if body is None:
        return pattern.sub("", text) if pattern.search(text) else text
    block = f"{begin}\n{body}{end}\n"
    return pattern.sub(block, text) if pattern.search(text) else (
        text + ("\n" if text and not text.endswith("\n") else "") + ("\n" if text else "") + block)


def _daemon_running(uid: int) -> bool:
    if not shutil.which("pgrep"):
        return False
    try:
        r = subprocess.run(["pgrep", "-u", str(uid), "-x", "hyprsunset"], capture_output=True, timeout=3)
    except (OSError, subprocess.SubprocessError):
        return False
    return r.returncode == 0


def _query_temp(uid: int, rundir: str) -> int | None:
    r = hyprland.hyprctl(uid, rundir, ["hyprsunset", "temperature"])
    if not r or r.returncode != 0:
        return None
    m = re.search(r"\d+", r.stdout)
    return int(m.group()) if m else None


def _push(uid: int, rundir: str, target: int | None) -> bool:
    """Retry until it sticks - a freshly-started daemon re-applies its own
    config-file default shortly after boot, which can override a value set
    right after starting it (confirmed in Omarchy's own toggle script)."""
    for _ in range(RETRY_ATTEMPTS):
        if target is None:
            r = hyprland.hyprctl(uid, rundir, ["hyprsunset", "identity"])
            if r and r.returncode == 0:
                return True
        else:
            hyprland.hyprctl(uid, rundir, ["hyprsunset", "temperature", str(target)])
            if _query_temp(uid, rundir) == target:
                return True
        time.sleep(RETRY_DELAY)
    return False


def _ensure_daemon(uid: int, rundir: str) -> None:
    if _daemon_running(uid):
        return
    sig, wl = hyprland.signature(rundir), _wayland_display(rundir)
    if not sig or not wl:
        return
    session.run_as_user(uid, rundir, ["setsid", "uwsm-app", "--", "hyprsunset"], wait=False,
                extra_env={"HYPRLAND_INSTANCE_SIGNATURE": sig, "WAYLAND_DISPLAY": wl})


def _kill_daemon(uid: int) -> None:
    if shutil.which("pkill"):
        subprocess.run(["pkill", "-u", str(uid), "-x", "hyprsunset"], capture_output=True, timeout=3)
    for _ in range(KILL_WAIT_ATTEMPTS):
        if not _daemon_running(uid):
            return
        time.sleep(KILL_WAIT_DELAY)


def _conf_body(cfg: dict) -> str:
    mode = cfg["mode"]
    if mode == "permanent":
        return f"profile {{\n    time = 00:00\n    temperature = {cfg['permanent_temp']}\n}}\n"
    if mode == "schedule":
        slots = sorted([(cfg["day_time"], cfg["day_temp"]), (cfg["night_time"], cfg["night_temp"])])
        return "".join(f"profile {{\n    time = {t}\n    temperature = {temp}\n}}\n" for t, temp in slots)
    return "profile {\n    time = 00:00\n    identity = true\n}\n"


_FOREIGN_PROFILE_RE = re.compile(r"^([ \t]*)profile[ \t]*\{[^{}]*\}[ \t]*\n?", re.MULTILINE)


def _neutralize_foreign_profiles(text: str) -> str:
    """Comment out any profile{} block outside CoolPilot's own (e.g. Omarchy's
    own unmodified default template, confirmed live to still be loaded and
    compete with CoolPilot's own schedule otherwise - hyprsunset has no concept
    of "only use CoolPilot's block", it just loads every profile in the file).
    Idempotent: an already-commented block no longer starts with "profile",
    so a repeat call leaves it alone."""
    def _comment(m: re.Match) -> str:
        indent = m.group(1)
        return "".join(f"{indent}# {ln[len(indent):]}\n" for ln in m.group(0).splitlines())
    return _FOREIGN_PROFILE_RE.sub(_comment, text)


def _write_conf(uid: int, cfg: dict) -> bool:
    """Returns whether the file's content actually changed - a running daemon
    only ever re-reads this file at its own startup, so its in-memory profiles
    go stale the moment this returns True while it's still running; the caller
    restarts it in that case, since otherwise the *old* profiles keep auto-
    firing at their own scheduled times regardless of what's pushed live."""
    path = _conf_path(uid)
    try:
        with open(path) as f:
            text = f.read()
    except OSError:
        text = ""
    pattern = re.compile(re.escape(CONF_BEGIN) + r".*?" + re.escape(CONF_END) + r"\n?", re.DOTALL)
    own_match = pattern.search(text)
    before, after = (text[:own_match.start()], text[own_match.end():]) if own_match else (text, "")
    if cfg["mode"] != "off":
        before, after = _neutralize_foreign_profiles(before), _neutralize_foreign_profiles(after)
    block = f"{CONF_BEGIN}\n{_conf_body(cfg)}{CONF_END}\n"
    if own_match:
        new_text = before + block + after
    else:
        new_text = before + ("\n" if before and not before.endswith("\n") else "") + ("\n" if before else "") + block
    if new_text == text:
        return False
    if os.path.exists(path):
        user_files.back_up(path, uid)
    user_files.write(path, new_text, uid)
    return True


def _write_autostart(uid: int, enabled: bool) -> None:
    """Make hyprsunset launch itself (via Hyprland's own `hl.on("hyprland.start",
    ...)` hook, the documented mechanism - see autostart.lua's own comments)
    whenever Hyprland starts, so the schedule survives a reboot/login with no
    CoolPilot service involved: nightlight.enforce() runs as root at boot,
    before any desktop session exists, so it can never reach a session that
    hasn't started yet."""
    path = _autostart_path(uid)
    try:
        with open(path) as f:
            text = f.read()
    except OSError:
        text = ""
    body = 'o.launch_on_start("hyprsunset")\n' if enabled else None
    new_text = _rewrite_block(text, AUTOSTART_BEGIN, AUTOSTART_END, body)
    if new_text == text:
        return
    user_files.write(path, new_text, uid)


def _active_target(cfg: dict) -> int | None:
    mode = cfg["mode"]
    if mode == "off":
        return None
    if mode == "permanent":
        return cfg["permanent_temp"]
    now = time.localtime()
    now_min = now.tm_hour * 60 + now.tm_min
    slots = sorted([(cfg["day_time"], cfg["day_temp"]), (cfg["night_time"], cfg["night_temp"])])
    to_min = lambda t: int(t[:2]) * 60 + int(t[3:])  # noqa: E731
    active = slots[-1][1]
    for t, temp in slots:
        if now_min >= to_min(t):
            active = temp
    return active


def _validate(mode: str, cfg: dict) -> None:
    if mode not in MODES:
        raise NightLightError(f"mode must be one of {MODES}")
    for key in ("permanent_temp", "day_temp", "night_temp"):
        t = cfg[key]
        if not isinstance(t, int) or isinstance(t, bool) or not (MIN_TEMP <= t <= MAX_TEMP):
            raise NightLightError(f"{key} must be between {MIN_TEMP} and {MAX_TEMP}")
    for key in ("day_time", "night_time"):
        if not isinstance(cfg[key], str) or not TIME_RE.match(cfg[key]):
            raise NightLightError(f"{key} must be HH:MM")
    if mode == "schedule" and cfg["day_time"] == cfg["night_time"]:
        raise NightLightError("day and night times can't be the same")


def check_saved(saved) -> dict:
    """A saved night light setup (from a backup), or NightLightError."""
    if not isinstance(saved, dict):
        raise NightLightError("the night light setup is malformed")
    cfg = {k: saved.get(k, default) for k, default in DEFAULTS.items()}
    _validate(cfg["mode"], cfg)
    return cfg


def restore(cfg: dict) -> dict:
    """Switch to a setup that passed check_saved(). It's saved even when it can't be applied here."""
    was = (config_store.config().get("nightlight") or {}).get("mode", "off")
    config_store.update_config(nightlight=cfg)
    if cfg["mode"] == "off" and was == "off":
        return {}
    if not hyprland.find_session():
        return {"nightlight": "skipped: no Hyprland session"}
    try:
        set_mode(**cfg)
        return {"nightlight": "ok"}
    except (NightLightError, OSError) as e:
        return {"nightlight": f"error: {e}"}


def describe() -> dict:
    cfg = {**DEFAULTS, **(config_store.config().get("nightlight") or {})}
    found = hyprland.find_session()
    if not found:
        return {"available": False, "daemon_running": False, "live_temp": None, **cfg}
    uid, rundir = found
    running = _daemon_running(uid)
    return {"available": True, "daemon_running": running,
            "live_temp": _query_temp(uid, rundir) if running else None, **cfg}


def set_mode(mode: str, *, permanent_temp: int | None = None,
             day_temp: int | None = None, day_time: str | None = None,
             night_temp: int | None = None, night_time: str | None = None,
             _save: bool = True) -> dict:
    prev = config_store.config().get("nightlight") or {}
    merged = {**DEFAULTS, **prev}
    for key, val in (("permanent_temp", permanent_temp), ("day_temp", day_temp), ("day_time", day_time),
                     ("night_temp", night_temp), ("night_time", night_time)):
        if val is not None:
            merged[key] = val
    merged["mode"] = mode
    _validate(mode, merged)

    found = hyprland.find_session()
    if not found:
        raise NightLightError("no Hyprland session found to apply this to")
    uid, rundir = found

    was_running = _daemon_running(uid)
    changed = _write_conf(uid, merged)
    _write_autostart(uid, mode != "off")
    if _save:
        config_store.update_config(nightlight=merged)

    if mode == "off":
        if was_running:
            _push(uid, rundir, None)
            _kill_daemon(uid)
        restarted = False
    else:
        restarted = changed and was_running
        if restarted:
            _kill_daemon(uid)
        _ensure_daemon(uid, rundir)
        _push(uid, rundir, _active_target(merged))

    result = describe()
    result["restarted"] = restarted
    return result


def enforce() -> dict:
    cfg = config_store.config().get("nightlight")
    if not cfg or cfg.get("mode", "off") == "off":
        return {}
    if not hyprland.find_session():
        return {"nightlight": "skipped: no Hyprland session"}
    try:
        set_mode(cfg.get("mode", "off"), permanent_temp=cfg.get("permanent_temp"),
                 day_temp=cfg.get("day_temp"), day_time=cfg.get("day_time"),
                 night_temp=cfg.get("night_temp"), night_time=cfg.get("night_time"),
                 _save=False)
        return {"nightlight": "ok"}
    except NightLightError as e:
        return {"nightlight": f"error: {e}"}
