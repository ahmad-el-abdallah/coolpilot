"""Black box: an always-on, low-rate recorder of what the laptop is doing.

Every INTERVAL seconds one row of sensor readings is committed to SQLite with
synchronous=FULL, so the last seconds before a hard freeze or reset are on disk.
After a crash is detected (via the journal, see crash_diagnostics.crash_history), the last
CRASH_WINDOW seconds of that session are copied into `crashes` and kept for good.

The same store feeds the History charts: rows are rolled up into per-minute
aggregates (`minutes`), kept for a year; raw rows are kept for SAMPLE_DAYS.

The NVIDIA GPU is only queried every GPU_EVERY seconds (nvidia-smi keeps a
sleeping GPU awake and costs battery); everything else is plain sysfs reads.

This is also the only source of boot/crash history on a system with no
systemd-journald (crash_diagnostics.crash_history() falls back to it): `shutdowns` records
one row per boot that stopped cleanly, written by install_shutdown_handler()'s
SIGTERM handler, which every init system sends a service before stopping it
(for a real shutdown/reboot, not just restarting the service). A boot with no
row there - and that isn't the one currently running - ended without stopping
cleanly, i.e. a freeze, reset or power loss.
"""
from __future__ import annotations

import json
import os
import signal
import sqlite3
import threading
import time

from ..hw import gpu, sensors, sysfs
from ..tuning import config_store, stability
from . import alerts, crash_diagnostics

DATA_DIR = os.environ.get("COOLPILOT_DATA_DIR", "/var/lib/coolpilot")
INTERVAL = float(os.environ.get("COOLPILOT_BLACKBOX_INTERVAL", "2"))
GPU_EVERY = 30.0
SAMPLE_DAYS = 3
MINUTE_DAYS = 365
CRASH_WINDOW = 120  # seconds of readings kept per crash

COLS = ["ts", "boot", "cpu_temp", "cpu_mhz", "cpu_usage", "load1", "gpu_temp", "gpu_w", "gpu_state",
        "ssd_temp", "ram_temp", "fan1", "fan2", "bat_w", "bat_v", "bat_pct", "ac",
        "profile", "stability"]

SCHEMA = f"""
CREATE TABLE IF NOT EXISTS samples ({", ".join(COLS)});
CREATE INDEX IF NOT EXISTS samples_ts ON samples(ts);
CREATE INDEX IF NOT EXISTS samples_boot ON samples(boot, ts);
CREATE TABLE IF NOT EXISTS minutes (
  ts INTEGER, boot TEXT, n INTEGER, cpu_temp REAL, cpu_temp_max REAL, gpu_temp REAL, gpu_temp_max REAL,
  cpu_usage REAL, bat_w REAL, fan REAL, ac INTEGER, stability INTEGER, profile TEXT,
  PRIMARY KEY (ts, boot));
CREATE TABLE IF NOT EXISTS crashes (boot TEXT PRIMARY KEY, start REAL, end REAL, samples TEXT);
CREATE TABLE IF NOT EXISTS shutdowns (boot TEXT PRIMARY KEY, ts REAL);
"""


def db_path() -> str:
    return os.path.join(DATA_DIR, "blackbox.db")


def connect() -> sqlite3.Connection:
    os.makedirs(DATA_DIR, exist_ok=True)
    con = sqlite3.connect(db_path(), timeout=10, check_same_thread=False)
    con.row_factory = sqlite3.Row
    con.execute("PRAGMA journal_mode=WAL")
    con.execute("PRAGMA synchronous=FULL")  # each reading is on disk before the next one
    con.executescript(SCHEMA)
    return con


def boot_id() -> str:
    return (sysfs.read("proc/sys/kernel/random/boot_id") or "unknown").replace("-", "")


def enabled() -> bool:
    return config_store.config().get("blackbox", True) is not False


# --------------------------------------------------------------------------- #
# clean-shutdown marker (init-system-agnostic boot/crash detection)
# --------------------------------------------------------------------------- #

def mark_clean_shutdown(boot: str | None = None, ts: float | None = None) -> None:
    con = connect()
    try:
        con.execute("INSERT OR REPLACE INTO shutdowns (boot, ts) VALUES (?, ?)",
                    (boot or boot_id(), ts if ts is not None else time.time()))
        con.commit()
    finally:
        con.close()


def clear_clean_shutdown() -> None:
    """The service is running again in a session it had marked as cleanly stopped
    (`rc-service coolpilot restart`): from here on that session can still freeze."""
    con = connect()
    try:
        con.execute("DELETE FROM shutdowns WHERE boot = ?", (boot_id(),))
        con.commit()
    finally:
        con.close()


def _on_sigterm(signum, frame) -> None:
    try:
        mark_clean_shutdown()
    except (sqlite3.Error, OSError):
        pass
    os._exit(0)


def install_shutdown_handler() -> None:
    """Call once, from the main thread, before the server starts serving. Every
    init system sends SIGTERM to stop a service - for a real shutdown/reboot,
    not just `systemctl restart`/`rc-service restart` - so this is how a clean
    stop gets recorded regardless of init system; see module docstring."""
    try:
        clear_clean_shutdown()
    except (sqlite3.Error, OSError):
        pass
    signal.signal(signal.SIGTERM, _on_sigterm)


def boots_from_samples(limit: int = 30) -> list[dict]:
    """Boot list built purely from this module's own data - used by
    crash_diagnostics.crash_history() when journalctl isn't available. `ending` comes from
    the shutdown marker above, not log text."""
    if not os.path.exists(db_path()):
        return []
    current = boot_id()
    con = connect()
    try:
        rollup(con)  # catch up the current boot's last finished minute
        rows = con.execute(
            "SELECT boot, MIN(ts) AS start, MAX(ts) AS last FROM minutes GROUP BY boot "
            "ORDER BY start DESC LIMIT ?", (limit,)).fetchall()
        boots = {r["boot"]: {"start": r["start"], "last": r["last"]} for r in rows}
        if current not in boots:
            # too new for a rolled-up minute yet - fall back to the raw samples
            r = con.execute("SELECT MIN(ts) AS start, MAX(ts) AS last FROM samples WHERE boot = ?",
                            (current,)).fetchone()
            if r and r["start"] is not None:
                boots[current] = {"start": r["start"], "last": r["last"]}
        clean = {r["boot"] for r in con.execute("SELECT boot FROM shutdowns")}
    finally:
        con.close()
    ordered = sorted(boots.items(), key=lambda kv: kv[1]["start"], reverse=True)[:limit]
    out = []
    rank = 0
    for boot, span in ordered:
        running = boot == current
        index = 0 if running else -(rank := rank + 1)
        end = time.time() if running else span["last"] + 60
        out.append({"index": index, "boot_id": boot, "start": span["start"], "end": end,
                    "ending": "running" if running else ("clean" if boot in clean else "crash"),
                    "minutes": round((end - span["start"]) / 60, 1)})
    return out


# --------------------------------------------------------------------------- #
# sampling
# --------------------------------------------------------------------------- #

class Sampler:
    def __init__(self):
        self.prev_stat: tuple[int, int] | None = None
        self.gpu_at = 0.0
        self.gpu: dict = {}

    def _usage(self) -> float | None:
        line = (sysfs.read("proc/stat") or "").splitlines()
        if not line:
            return None
        parts = [int(x) for x in line[0].split()[1:]]
        idle, total = parts[3] + parts[4], sum(parts)
        prev, self.prev_stat = self.prev_stat, (idle, total)
        if not prev or total == prev[1]:
            return None
        return round(100 * (1 - (idle - prev[0]) / (total - prev[1])), 1)

    def _gpu(self, now: float) -> tuple[float | None, float | None, str | None]:
        state = gpu.power_state()
        if state is None or state == "suspended":
            return None, None, state
        if now - self.gpu_at >= GPU_EVERY:
            snap = gpu.snapshot()
            self.gpu = {"temp": snap.get("temp"), "w": snap.get("watts")}
            self.gpu_at = now
        return self.gpu.get("temp"), self.gpu.get("w"), state

    def sample(self) -> dict:
        now = time.time()
        cpu = next((d for d in map(sysfs.find_hwmon, sensors.CPU_TEMP_DRIVERS) if d), None)
        nvme = sysfs.find_hwmon("nvme")
        asus = sysfs.find_hwmon("asus")
        ram = [sensors.read_milli(f"{d}/temp1_input") for d in sysfs.find_all_hwmon("spd5118")]
        bat = sysfs.battery() or "sys/class/power_supply/none"
        volt, power = sensors.battery_volt_power(bat)
        gpu_temp, gpu_w, gpu_state = self._gpu(now)
        return {
            "ts": now, "boot": boot_id(),
            "cpu_temp": sensors.read_milli(f"{cpu}/temp1_input") if cpu else None,
            "cpu_mhz": sensors.cpu_mhz()["avg"],
            "cpu_usage": self._usage(),
            "load1": float((sysfs.read("proc/loadavg") or "0").split()[0]),
            "gpu_temp": gpu_temp, "gpu_w": gpu_w, "gpu_state": gpu_state,
            "ssd_temp": sensors.read_milli(f"{nvme}/temp1_input") if nvme else None,
            "ram_temp": max((t for t in ram if t is not None), default=None),
            "fan1": sysfs.read_int(f"{asus}/fan1_input") if asus else None,
            "fan2": sysfs.read_int(f"{asus}/fan2_input") if asus else None,
            "bat_w": round(power / 1e6, 2) if power else None,
            "bat_v": round(volt / 1e6, 3) if volt else None,
            "bat_pct": sysfs.read_int(f"{bat}/capacity"),
            "ac": 1 if sysfs.on_ac() else 0,
            "profile": sysfs.read("sys/firmware/acpi/platform_profile"),
            "stability": 1 if stability.is_on() else 0,
        }


def record(con: sqlite3.Connection, sample: dict) -> None:
    con.execute(f"INSERT INTO samples ({', '.join(COLS)}) VALUES ({', '.join('?' * len(COLS))})",
                [sample.get(c) for c in COLS])
    con.commit()


def rollup(con: sqlite3.Connection, until: float | None = None) -> None:
    """Aggregate finished minutes into `minutes` (idempotent)."""
    until = (until if until is not None else time.time()) // 60 * 60
    row = con.execute("SELECT MAX(ts) FROM minutes").fetchone()
    since = (row[0] + 60) if row and row[0] is not None else 0
    con.execute("""
        INSERT OR REPLACE INTO minutes (ts, boot, n, cpu_temp, cpu_temp_max, gpu_temp, gpu_temp_max,
                                        cpu_usage, bat_w, fan, ac, stability, profile)
        SELECT CAST(ts / 60 AS INTEGER) * 60 AS m, boot, COUNT(*), AVG(cpu_temp), MAX(cpu_temp),
               AVG(gpu_temp), MAX(gpu_temp), AVG(cpu_usage), AVG(bat_w),
               AVG((COALESCE(fan1, 0) + COALESCE(fan2, 0)) / 2.0),
               MAX(ac), MAX(stability), MAX(profile)
        FROM samples WHERE ts >= ? AND ts < ? GROUP BY m, boot""", (since, until))
    con.commit()


def prune(con: sqlite3.Connection, now: float | None = None) -> None:
    now = now or time.time()
    con.execute("DELETE FROM samples WHERE ts < ?", (now - SAMPLE_DAYS * 86400,))
    con.execute("DELETE FROM minutes WHERE ts < ?", (now - MINUTE_DAYS * 86400,))
    con.commit()


def capture_crashes(con: sqlite3.Connection) -> int:
    """Keep the last CRASH_WINDOW seconds of every session that ended in a crash."""
    added = 0
    known = {r[0] for r in con.execute("SELECT boot FROM crashes")}
    for b in crash_diagnostics.crash_history(limit=60):
        if b["ending"] != "crash" or b["boot_id"] in known:
            continue
        rows = con.execute("SELECT * FROM samples WHERE boot = ? AND ts >= "
                           "(SELECT MAX(ts) FROM samples WHERE boot = ?) - ? ORDER BY ts",
                           (b["boot_id"], b["boot_id"], CRASH_WINDOW)).fetchall()
        con.execute("INSERT OR REPLACE INTO crashes (boot, start, end, samples) VALUES (?, ?, ?, ?)",
                    (b["boot_id"], b["start"], b["end"], json.dumps([dict(r) for r in rows]) if rows else None))
        added += 1
    con.commit()
    return added


# --------------------------------------------------------------------------- #
# background thread (started by the service, not by tests)
# --------------------------------------------------------------------------- #

_stop = threading.Event()
_thread: threading.Thread | None = None
_last: dict = {}
_error: str | None = None


def _loop() -> None:
    global _last, _error
    try:
        con = connect()
        rollup(con)             # the previous session's last minutes, incl. a crash
        capture_crashes(con)
    except (sqlite3.Error, OSError) as e:
        _error = str(e)
        return
    sampler = Sampler()
    watcher = alerts.Watcher()
    try:
        crashes = crash_events(limit=5)
        watcher.crash(crashes[0] if crashes else None)
    except (sqlite3.Error, OSError, ValueError):
        pass
    last_minute = last_prune = last_crash_check = last_retry = time.time()
    retry_every = _retry_seconds()
    while not _stop.wait(INTERVAL):
        recording = enabled()
        if not recording and not alerts.settings()["enabled"]:
            continue
        try:
            s = sampler.sample()
            watcher.check(s)  # alerts work even with the recorder switched off
            now = time.time()
            if now // retry_every != last_retry // retry_every:
                alerts.retry_pending()
            last_retry = now
            if not recording:
                last_minute = now
                continue
            record(con, s)
            _last, _error = s, None
            if now // 60 != last_minute // 60:
                rollup(con)
                last_minute = now
            if now - last_crash_check > 600:
                capture_crashes(con)
                last_crash_check = now
            if now - last_prune > 3600:
                prune(con)
                last_prune = now
        except (sqlite3.Error, OSError, ValueError) as e:
            _error = str(e)


def _retry_seconds() -> float:
    """How often alerts nobody saw are tried again: a minute (COOLPILOT_ALERT_RETRY_SECONDS is for tests)."""
    try:
        return max(0.05, float(os.environ.get("COOLPILOT_ALERT_RETRY_SECONDS", "60")))
    except ValueError:
        return 60.0


def start() -> None:
    global _thread
    if _thread and _thread.is_alive():
        return
    _stop.clear()
    _thread = threading.Thread(target=_loop, name="blackbox", daemon=True)
    _thread.start()


def stop() -> None:
    _stop.set()


# --------------------------------------------------------------------------- #
# reading (API)
# --------------------------------------------------------------------------- #

def last_sample() -> dict:
    """The recorder's newest reading, {} before the first one."""
    return _last


def status() -> dict:
    size = sum(os.path.getsize(p) for p in (db_path(), db_path() + "-wal") if os.path.exists(p))
    out = {"enabled": enabled(), "interval": INTERVAL, "running": bool(_thread and _thread.is_alive()),
           "error": _error, "db_bytes": size, "last": _last or None,
           "oldest": None, "samples": 0, "crashes_kept": 0}
    if os.path.exists(db_path()):
        con = connect()
        try:
            out["oldest"] = con.execute("SELECT MIN(ts) FROM minutes").fetchone()[0]
            out["samples"] = con.execute("SELECT COUNT(*) FROM samples").fetchone()[0]
            out["crashes_kept"] = con.execute("SELECT COUNT(*) FROM crashes WHERE samples IS NOT NULL").fetchone()[0]
        finally:
            con.close()
    return out


def _summary(samples: list[dict], end: float) -> dict:
    """What the laptop was doing in the recorded window before a crash."""
    if not samples:
        return {}

    def peak(k):
        vals = [s[k] for s in samples if s.get(k) is not None]
        return max(vals) if vals else None

    def mean(k):
        vals = [s[k] for s in samples if s.get(k) is not None]
        return round(sum(vals) / len(vals), 1) if vals else None

    last = samples[-1]
    return {
        "seconds": round(last["ts"] - samples[0]["ts"]),
        "last_ts": last["ts"],
        "gap_to_end": round(end - last["ts"], 1) if end else None,
        "cpu_temp_last": last.get("cpu_temp"), "cpu_temp_max": peak("cpu_temp"),
        "cpu_usage_avg": mean("cpu_usage"), "cpu_mhz_last": last.get("cpu_mhz"),
        "gpu_temp_max": peak("gpu_temp"), "gpu_state": last.get("gpu_state"),
        "ssd_temp_max": peak("ssd_temp"), "ram_temp_max": peak("ram_temp"),
        "bat_w_last": last.get("bat_w"), "ac": bool(last.get("ac")),
        "profile": last.get("profile"), "stability": bool(last.get("stability")),
    }


def crash_events(limit: int = 60) -> list[dict]:
    """Crash sessions (newest first) with the black box's last readings where recorded."""
    kept: dict[str, list[dict] | None] = {}
    if os.path.exists(db_path()):
        con = connect()
        try:
            for r in con.execute("SELECT boot, samples FROM crashes"):
                kept[r["boot"]] = json.loads(r["samples"]) if r["samples"] else None
        finally:
            con.close()
    out = []
    for b in crash_diagnostics.crash_history(limit=limit):
        if b["ending"] != "crash":
            continue
        samples = kept.get(b["boot_id"]) or []
        out.append({"boot": b["boot_id"], "start": b["start"], "end": b["end"], "minutes": b["minutes"],
                    "recorded": bool(samples), "summary": _summary(samples, b["end"])})
    return out


def crash_detail(boot: str) -> dict | None:
    if not os.path.exists(db_path()):
        return None
    con = connect()
    try:
        r = con.execute("SELECT * FROM crashes WHERE boot = ?", (boot,)).fetchone()
    finally:
        con.close()
    if not r:
        return None
    samples = json.loads(r["samples"]) if r["samples"] else []
    return {"boot": boot, "start": r["start"], "end": r["end"], "samples": samples,
            "summary": _summary(samples, r["end"])}


RANGES = {"6h": (6 * 3600, 60), "24h": (86400, 240), "7d": (7 * 86400, 1800),
          "30d": (30 * 86400, 7200), "90d": (90 * 86400, 21600)}


def history(rng: str) -> dict:
    if rng not in RANGES:
        raise ValueError(f"range must be one of {list(RANGES)}")
    span, bucket = RANGES[rng]
    now = time.time()
    points: list[dict] = []
    oldest = None
    if os.path.exists(db_path()):
        con = connect()
        try:
            rollup(con)  # include the minutes finished since the recorder last rolled up
            oldest = con.execute("SELECT MIN(ts) FROM minutes").fetchone()[0]
            rows = con.execute("""
                SELECT CAST(ts / ? AS INTEGER) * ? AS t,
                       AVG(cpu_temp) AS cpu, MAX(cpu_temp_max) AS cpu_max,
                       AVG(gpu_temp) AS gpu, MAX(gpu_temp_max) AS gpu_max,
                       AVG(cpu_usage) AS usage, AVG(bat_w) AS bat_w, AVG(fan) AS fan,
                       AVG(ac) AS ac, AVG(stability) AS stab, SUM(n) AS n
                FROM minutes WHERE ts >= ? GROUP BY t ORDER BY t""",
                               (bucket, bucket, now - span)).fetchall()
            points = [{k: (round(r[k], 1) if isinstance(r[k], float) else r[k]) for k in r.keys()} for r in rows]
        finally:
            con.close()
    crashes = [{"t": b["end"], "boot": b["boot_id"], "minutes": b["minutes"]}
               for b in crash_diagnostics.crash_history(limit=200) if b["ending"] == "crash" and b["end"] >= now - span]
    return {"range": rng, "bucket": bucket, "from": now - span, "to": now,
            "oldest": oldest, "points": points, "crashes": crashes}
