"""Desktop alerts: CPU too hot, Stability mode switched off, and "the laptop froze or restarted" after a crash.

The black box calls check() with every reading. Alerts go to every logged-in
desktop user as a normal notification, and are kept in a short list the web app
shows. Each alert can be switched off, and all of them at once.

Delivery works on any systemd distro and desktop: the service runs as root, so
it talks to each user's session bus (/run/user/<uid>/bus) as that user, with
notify-send (libnotify) when installed, else gdbus (GLib) or busctl (systemd,
always there). All of them speak the freedesktop Notifications protocol that
GNOME, KDE, mako, dunst, swaync, etc. implement.
"""
from __future__ import annotations

import os
import shutil
import threading
import time

from ..desktop.session import run_as_user, sessions
from ..tuning import config_store

RECENT_MAX = 30
PENDING_MAX_AGE = 3600  # an alert that found no desktop is retried for an hour (e.g. a crash alert at boot)

KINDS: dict[str, dict] = {
    "cpu_hot": {
        "label": "CPU too hot",
        "help": "When the CPU stays at or above this temperature for a few seconds.",
        "threshold": 90, "min": 70, "max": 105, "unit": "°C", "cooldown": 600,
    },
    "battery_low": {
        "label": "Battery low",
        "help": "When the battery drops to this level while the charger is unplugged.",
        "threshold": 20, "min": 5, "max": 50, "unit": "%", "cooldown": 0,
    },
    "stability_off": {
        "label": "Stability mode switched off",
        "help": "When Stability mode turns off, so the freeze protection isn't active any more.",
        "cooldown": 0,
    },
    "crash": {
        "label": "Freeze or unexpected restart",
        "help": "After the laptop comes back from a freeze or reset, with a link to what the black box recorded.",
        "cooldown": 0,
    },
}
SUSTAIN = 3  # readings in a row above the CPU threshold (~6 s) before alerting
SHOW_MS = 15000  # how long a normal pop-up stays (servers may use their own timing)
BATTERY_CRITICAL = 10  # second follow-up warning if the battery keeps draining after the main alert
# Omarchy hides notifications while a window is fullscreen (or on Do Not Disturb), except critical
# ones whose sender name is exactly "notify-send". A low battery must not be swallowed by that.
OMARCHY_SHELL = os.environ.get("COOLPILOT_OMARCHY_SHELL", "/usr/share/omarchy/shell")   # the variable is for tests
QUIET_PROOF = {"battery_low"}


# --------------------------------------------------------------------------- #
# settings
# --------------------------------------------------------------------------- #

def settings() -> dict:
    """Effective settings: defaults overlaid with what the user changed."""
    stored = config_store.config().get("alerts") or {}
    items = {}
    for kind, spec in KINDS.items():
        user = (stored.get("items") or {}).get(kind) or {}
        item = {"enabled": user.get("enabled", True) is not False}
        if "threshold" in spec:
            t = user.get("threshold", spec["threshold"])
            item["threshold"] = t if isinstance(t, int) and spec["min"] <= t <= spec["max"] else spec["threshold"]
        items[kind] = item
    return {"enabled": stored.get("enabled", True) is not False, "items": items}


def normalize(body: dict) -> dict:
    """Validate an update ({enabled?, items?: {kind: {enabled?, threshold?}}}) -> stored form."""
    cur = settings()
    if "enabled" in body:
        if not isinstance(body["enabled"], bool):
            raise ValueError("enabled must be true or false")
        cur["enabled"] = body["enabled"]
    for kind, upd in (body.get("items") or {}).items():
        if kind not in KINDS or not isinstance(upd, dict):
            raise ValueError(f"unknown alert '{kind}'")
        spec = KINDS[kind]
        if "enabled" in upd:
            if not isinstance(upd["enabled"], bool):
                raise ValueError(f"{spec['label']}: enabled must be true or false")
            cur["items"][kind]["enabled"] = upd["enabled"]
        if "threshold" in upd:
            t = upd["threshold"]
            if "threshold" not in spec:
                raise ValueError(f"{spec['label']} has no threshold")
            if isinstance(t, bool) or not isinstance(t, int) or not spec["min"] <= t <= spec["max"]:
                raise ValueError(f"{spec['label']}: threshold must be {spec['min']}-{spec['max']} {spec['unit']}")
            cur["items"][kind]["threshold"] = t
    return cur


def update(body: dict) -> dict:
    config_store.update_config(alerts=normalize(body))
    return state()


def is_on(kind: str) -> bool:
    s = settings()
    return s["enabled"] and s["items"][kind]["enabled"]


# --------------------------------------------------------------------------- #
# delivery
# --------------------------------------------------------------------------- #

def _commands(title: str, body: str, critical: bool, bypass_quiet: bool = False) -> list[list[str]]:
    app = "CoolPilot"
    if bypass_quiet and critical and os.path.isdir(OMARCHY_SHELL):
        app = "notify-send"
    urgency = "critical" if critical else "normal"
    # 0 = stay on screen until dismissed (freedesktop spec) for critical alerts
    timeout = "0" if critical else str(SHOW_MS)
    cmds = []
    if shutil.which("notify-send"):
        cmds.append(["notify-send", "-a", app, "-i", "coolpilot",
                     "-u", urgency, "-t", timeout, title, body])
    if shutil.which("gdbus"):
        cmds.append(["gdbus", "call", "--session", "--dest", "org.freedesktop.Notifications",
                     "--object-path", "/org/freedesktop/Notifications",
                     "--method", "org.freedesktop.Notifications.Notify",
                     app, "0", "coolpilot", title, body, "[]",
                     f"{{'urgency': <byte {2 if critical else 1}>}}", timeout])
    if shutil.which("busctl"):
        cmds.append(["busctl", "--user", "call", "org.freedesktop.Notifications",
                     "/org/freedesktop/Notifications", "org.freedesktop.Notifications", "Notify",
                     "susssasa{sv}i", app, "0", "coolpilot", title, body,
                     "0", "1", "urgency", "y", "2" if critical else "1", timeout])
    return cmds


def _send_one(uid: int, rundir: str, title: str, body: str, critical: bool,
              bypass_quiet: bool = False) -> str | None:
    """Show one notification on one user's desktop -> the tool that worked, or None."""
    for cmd in _commands(title, body, critical, bypass_quiet):
        r = run_as_user(uid, rundir, cmd)
        if r is not None and r.returncode == 0:
            return cmd[0]
    return None


def deliver(title: str, body: str, critical: bool = False, bypass_quiet: bool = False) -> dict:
    sent, tools = 0, set()
    for uid, rundir in sessions():
        tool = _send_one(uid, rundir, title, body, critical, bypass_quiet)
        if tool:
            sent += 1
            tools.add(tool)
    return {"sent": sent, "via": sorted(tools)}


# --------------------------------------------------------------------------- #
# the recent list + retrying alerts nobody saw yet
# --------------------------------------------------------------------------- #

_lock = threading.Lock()
_pending: list[dict] = []


def _remember(alert: dict) -> None:
    with _lock:
        recent = [a for a in (config_store.config().get("alerts_recent") or []) if a.get("id") != alert["id"]]
        config_store.update_config(alerts_recent=([alert] + recent)[:RECENT_MAX])


def fire(kind: str, title: str, body: str, critical: bool = False, now: float | None = None) -> dict:
    """Record an alert and show it on the desktop (in the background)."""
    now = now or time.time()
    alert = {"id": f"{kind}-{int(now * 1000)}", "kind": kind, "ts": now, "title": title, "body": body,
             "critical": critical, "sent": None}
    _remember(alert)
    _deliver_later(alert)
    return alert


def _deliver_later(alert: dict) -> None:
    def run():
        r = deliver(alert["title"], alert["body"], alert["critical"],
                    bypass_quiet=alert["kind"] in QUIET_PROOF)
        if r["sent"]:
            alert["sent"] = time.time()
            _remember(alert)
        elif time.time() - alert["ts"] < PENDING_MAX_AGE:
            with _lock:
                _pending.append(alert)
    threading.Thread(target=run, name="alert", daemon=True).start()


def retry_pending() -> None:
    """Show alerts that found no desktop earlier (called every minute or so)."""
    with _lock:
        todo = [a for a in _pending if time.time() - a["ts"] < PENDING_MAX_AGE]
        _pending.clear()
    if todo and sessions():
        for a in todo:
            _deliver_later(a)
    else:
        with _lock:
            _pending.extend(todo)


def recent() -> list[dict]:
    return config_store.config().get("alerts_recent") or []


def clear_recent() -> None:
    config_store.update_config(alerts_recent=[])


def test() -> dict:
    r = deliver("CoolPilot test alert", "Desktop alerts work. You can change them on the Alerts page.")
    if not r["sent"]:
        r["error"] = ("no desktop session could show it" if sessions()
                      else "no logged-in desktop session found")
    return r


def state() -> dict:
    s = settings()
    return {
        "enabled": s["enabled"],
        "items": [{"kind": k, **{f: v for f, v in spec.items() if f != "cooldown"}, **s["items"][k]}
                  for k, spec in KINDS.items()],
        "recent": recent(),
        "desktops": len(sessions()),
        "tools": [t for t in ("notify-send", "gdbus", "busctl") if shutil.which(t)],
    }


# --------------------------------------------------------------------------- #
# watching the readings (called by the black box)
# --------------------------------------------------------------------------- #

class Watcher:
    def __init__(self):
        self.hot_run = 0
        self.hot_armed = True
        self.bat_armed = True
        self.bat_crit_armed = True
        self.last: dict[str, float] = {}
        self.stability: bool | None = None

    def _cooled(self, kind: str, now: float) -> bool:
        return now - self.last.get(kind, 0) >= KINDS[kind]["cooldown"]

    def check(self, s: dict, now: float | None = None) -> list[dict]:
        now = now or s.get("ts") or time.time()
        cfg = settings()
        fired = []
        on = lambda k: cfg["enabled"] and cfg["items"][k]["enabled"]  # noqa: E731

        # CPU too hot: a few readings in a row, then not again until it cooled down 5 °C
        temp, limit = s.get("cpu_temp"), cfg["items"]["cpu_hot"]["threshold"]
        if temp is not None:
            self.hot_run = self.hot_run + 1 if temp >= limit else 0
            if temp < limit - 5:
                self.hot_armed = True
            if on("cpu_hot") and self.hot_run >= SUSTAIN and self.hot_armed and self._cooled("cpu_hot", now):
                self.hot_armed = False
                self.last["cpu_hot"] = now
                fired.append(fire("cpu_hot", f"CPU is very hot: {round(temp)}°C",
                                  "Put the laptop on a hard, flat surface and let it cool down. "
                                  "Stability mode or Silent mode lower the heat.", critical=True, now=now))

        # Battery low: stays on screen until dismissed (critical), once per discharge at the chosen
        # level, plus one final warning at <= 10 % if the laptop is still unplugged. Re-arms when
        # the charger is plugged in, or the level climbs 3 % above the limit.
        # `s` is a black-box Sampler reading: flat `bat_pct` + `ac` (1 = charger connected).
        pct = s.get("bat_pct")
        if pct is not None:
            blimit = cfg["items"]["battery_low"]["threshold"]
            on_ac = bool(s.get("ac"))
            if on_ac or pct > blimit + 3:
                self.bat_armed = True
            if on_ac or pct > BATTERY_CRITICAL + 3:
                self.bat_crit_armed = True
            if not on_ac and on("battery_low"):
                if pct <= blimit and self.bat_armed:
                    self.bat_armed = False
                    if pct <= BATTERY_CRITICAL:
                        self.bat_crit_armed = False
                    fired.append(fire("battery_low", f"Battery low: {pct}%",
                                      "Plug in the charger soon. Silent mode saves power until then.",
                                      critical=True, now=now))
                elif pct <= BATTERY_CRITICAL and self.bat_crit_armed:
                    self.bat_crit_armed = False
                    fired.append(fire("battery_low", f"Battery critically low: {pct}%",
                                      "Plug in the charger now before the laptop shuts down.",
                                      critical=True, now=now))

        # Stability mode on -> off (not at startup)
        stab = bool(s.get("stability"))
        if self.stability and not stab and on("stability_off"):
            fired.append(fire("stability_off", "Stability mode is off",
                              "The freeze protection isn't active any more. Turn it back on from CoolPilot "
                              "or with: coolpilot stability on", now=now))
        self.stability = stab
        return fired

    def crash(self, event: dict | None, now: float | None = None) -> dict | None:
        """Alert once about a crash that ended a recent session (called at startup)."""
        now = now or time.time()
        if not event or not is_on("crash") or now - event["end"] > 86400:
            return None
        cfg = config_store.config()
        if event["boot"] in (cfg.get("crash_alerted"), cfg.get("crash_seen")):
            return None
        config_store.update_config(crash_alerted=event["boot"])
        when = time.strftime("%H:%M on %b %d", time.localtime(event["end"]))
        return fire("crash", "The laptop froze or restarted",
                    f"It stopped unexpectedly at {when}. Open CoolPilot → History to see what the black box "
                    "recorded in its last 2 minutes.", critical=True, now=now)
