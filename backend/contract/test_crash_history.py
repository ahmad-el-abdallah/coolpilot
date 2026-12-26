"""Crashed sessions: how the service finds them, what the black box kept, and what the History page draws.

The history is seeded in the file (the stored format, see test_blackbox_schema.py) before the service starts, as a laptop that froze
and rebooted would have left it. Each test has its own data folder. Without a journal the history comes from the recorder alone
(a boot with no clean-shutdown marker was a crash); with `journalctl` on the PATH the journal decides, which the tests fake."""
import json
import os
import sqlite3
import tempfile
import time

import faketree
from faketree import CRASH_BOOT, BIN

CLEAN_BOOT = "b" * 32
NOW_BOOT = "11111111222233334444555555555555"
COLS = ["ts", "boot", "cpu_temp", "cpu_mhz", "cpu_usage", "load1", "gpu_temp", "gpu_w", "gpu_state", "ssd_temp", "ram_temp",
        "fan1", "fan2", "bat_w", "bat_v", "bat_pct", "ac", "profile", "stability"]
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
T = int(time.time() // 60 * 60)          # the start of this minute: seeded sessions end well before it


def seed(folder, boot, start, count, step=10, clean_at=None):
    """`count` readings of a session, one every `step` seconds from `start`: the CPU warms up 1 °C a reading."""
    os.makedirs(folder, exist_ok=True)
    con = sqlite3.connect(os.path.join(folder, "blackbox.db"))
    con.execute("PRAGMA journal_mode=WAL")
    con.executescript(SCHEMA)
    for i in range(count):
        con.execute(f"INSERT INTO samples ({', '.join(COLS)}) VALUES ({', '.join('?' * len(COLS))})",
                    [start + i * step, boot, 60.0 + i, 2000, 40.0, 1.5, 70.0, 35.0, "active", 45.0, None,
                     3000, 3100, 30.5, 15.2, 80, 0, "performance", 0])
    if clean_at is not None:
        con.execute("INSERT OR REPLACE INTO shutdowns (boot, ts) VALUES (?, ?)", (boot, clean_at))
    con.commit()
    con.close()


def wait_kept(client, kept=1, seconds=15):
    """The service has caught up with the history it started on (the crash it kept, from the first lines of its start). Python does this in its
    recorder thread after it already answers, so a test that looks at once would race it."""
    deadline = time.time() + seconds
    while time.time() < deadline:
        if client.get("/api/blackbox").get_json()["crashes_kept"] >= kept:
            return
        time.sleep(0.05)
    raise AssertionError("the crash was not kept")


def history_folder():
    folder = tempfile.mkdtemp(prefix="coolpilot-contract-crash-")
    seed(folder, CLEAN_BOOT, T - 7200, 19, clean_at=T - 7000)     # three minutes, stopped on purpose
    seed(folder, CRASH_BOOT, T - 3600, 31)                        # five minutes, then nothing: a freeze
    return folder


def test_a_session_without_a_clean_stop_is_a_crash(start_service):
    s = start_service({"COOLPILOT_DATA_DIR": history_folder()}).client
    boots = s.get("/api/diag/crashes").get_json()["boots"]
    assert boots == [
        {"index": -1, "boot_id": CRASH_BOOT, "start": T - 3600, "end": T - 3240, "ending": "crash", "minutes": 6.0},
        {"index": -2, "boot_id": CLEAN_BOOT, "start": T - 7200, "end": T - 6960, "ending": "clean", "minutes": 4.0}]
    assert abs(s.get("/api/diag/crashes").get_json()["now"] - time.time()) < 60


def test_the_black_box_keeps_the_last_two_minutes_of_a_crash(start_service):
    s = start_service({"COOLPILOT_DATA_DIR": history_folder()}).client
    wait_kept(s)
    crashes = s.get("/api/blackbox/crashes").get_json()
    assert crashes["seen"] is None and len(crashes["crashes"]) == 1
    event = crashes["crashes"][0]
    assert event["boot"] == CRASH_BOOT and event["recorded"] is True and event["minutes"] == 6.0
    assert event["start"] == T - 3600 and event["end"] == T - 3240
    assert event["summary"] == {
        "seconds": 120, "last_ts": T - 3300, "gap_to_end": 60.0, "cpu_temp_last": 90.0, "cpu_temp_max": 90.0,
        "cpu_usage_avg": 40.0, "cpu_mhz_last": 2000, "gpu_temp_max": 70.0, "gpu_state": "active", "ssd_temp_max": 45.0,
        "ram_temp_max": None, "bat_w_last": 30.5, "ac": False, "profile": "performance", "stability": False}
    d = s.get("/api/blackbox/crashes/" + CRASH_BOOT).get_json()
    assert d["boot"] == CRASH_BOOT and d["start"] == T - 3600 and d["end"] == T - 3240 and d["summary"] == event["summary"]
    assert len(d["samples"]) == 13 and d["samples"][0]["ts"] == T - 3420 and d["samples"][-1]["cpu_temp"] == 90.0
    assert set(d["samples"][0]) == set(COLS) and d["samples"][0]["ram_temp"] is None and d["samples"][0]["gpu_state"] == "active"
    assert s.get("/api/blackbox/crashes/" + CLEAN_BOOT).status_code == 404       # it stopped on purpose: nothing to keep
    status = s.get("/api/blackbox").get_json()
    assert status["crashes_kept"] == 1 and status["samples"] == 50 and status["oldest"] == T - 7200


def test_history_draws_the_minutes_and_marks_the_crash(start_service):
    s = start_service({"COOLPILOT_DATA_DIR": history_folder()}).client
    h = s.get("/api/history?range=24h").get_json()
    assert h["range"] == "24h" and h["bucket"] == 240 and h["oldest"] == T - 7200
    assert h["to"] - h["from"] == 86400 and abs(h["to"] - time.time()) < 60
    assert h["crashes"] == [{"t": T - 3240, "boot": CRASH_BOOT, "minutes": 6.0}]
    points = h["points"]
    assert sum(p["n"] for p in points) == 50
    assert [p["t"] for p in points] == sorted(p["t"] for p in points) and all(p["t"] % 240 == 0 for p in points)
    assert set(points[0]) == {"t", "cpu", "cpu_max", "gpu", "gpu_max", "usage", "bat_w", "fan", "ac", "stab", "n"}
    assert max(p["cpu_max"] for p in points) == 90.0 and points[-1]["usage"] == 40.0 and points[-1]["fan"] == 3050.0
    assert h["points"] == s.get("/api/history").get_json()["points"]             # 24h is the default
    short = s.get("/api/history?range=6h").get_json()
    assert short["bucket"] == 60 and short["crashes"] == h["crashes"] and sum(p["n"] for p in short["points"]) == 50
    assert s.get("/api/history?range=30d").get_json()["bucket"] == 7200


def test_old_history_is_left_out_of_a_short_range(start_service):
    folder = tempfile.mkdtemp(prefix="coolpilot-contract-crash-")
    seed(folder, CRASH_BOOT, T - 86400 * 2, 31)                  # a crash two days ago
    s = start_service({"COOLPILOT_DATA_DIR": folder}).client
    assert s.get("/api/history?range=6h").get_json()["crashes"] == []
    assert s.get("/api/history?range=6h").get_json()["points"] == []
    h = s.get("/api/history?range=7d").get_json()
    assert [c["boot"] for c in h["crashes"]] == [CRASH_BOOT] and sum(p["n"] for p in h["points"]) == 31


def test_a_restart_does_not_keep_a_crash_twice(start_service):
    folder = history_folder()
    start_service({"COOLPILOT_DATA_DIR": folder}).stop()
    s = start_service({"COOLPILOT_DATA_DIR": folder}).client
    wait_kept(s)
    assert len(s.get("/api/blackbox/crashes").get_json()["crashes"]) == 1
    assert s.get("/api/blackbox").get_json()["crashes_kept"] == 1


# --------------------------------------------------------------------------- #
# with a journal
# --------------------------------------------------------------------------- #

JOURNAL_CLEAN = "c" * 32
JOURNAL_CRASH = "d" * 32


def fake_journalctl(list_boots):
    """A journalctl that lists `list_boots` for --list-boots (anything for `-o json`: see each test) and, for one boot's last lines, ends
    the clean boot with its shutdown messages and the other without. Everything else it prints nothing for."""
    script = f"""#!/bin/sh
case "$*" in
  *--list-boots*) {list_boots} ;;
  *"-b {JOURNAL_CLEAN}"*) printf '%s\\n' 'Started something' 'systemd-journald[1]: Journal stopped' ;;
  *"-b {JOURNAL_CRASH}"*) printf '%s\\n' 'Started something' 'kernel: still running' ;;
esac
exit 0
"""
    path = os.path.join(BIN, "journalctl")
    with open(path, "w") as f:
        f.write(script)
    os.chmod(path, 0o755)


def journal_folder():
    folder = tempfile.mkdtemp(prefix="coolpilot-contract-crash-")
    seed(folder, JOURNAL_CRASH, T - 3600, 31)
    return folder


def test_the_journal_decides_which_boots_ended_badly(start_service):
    boots = [{"index": -2, "boot_id": JOURNAL_CLEAN, "first_entry": (T - 9000) * 1e6, "last_entry": (T - 7200) * 1e6},
             {"index": -1, "boot_id": JOURNAL_CRASH, "first_entry": (T - 3600) * 1e6, "last_entry": (T - 3300) * 1e6},
             {"index": 0, "boot_id": NOW_BOOT, "first_entry": (T - 600) * 1e6, "last_entry": T * 1e6}]
    fake_journalctl("printf '%s\\n' '" + json.dumps(boots) + "'")
    s = start_service({"COOLPILOT_DATA_DIR": journal_folder()}).client
    wait_kept(s)
    got = s.get("/api/diag/crashes").get_json()["boots"]
    assert got == [
        {"index": 0, "boot_id": NOW_BOOT, "start": T - 600, "end": T, "ending": "running", "minutes": 10.0},
        {"index": -1, "boot_id": JOURNAL_CRASH, "start": T - 3600, "end": T - 3300, "ending": "crash", "minutes": 5.0},
        {"index": -2, "boot_id": JOURNAL_CLEAN, "start": T - 9000, "end": T - 7200, "ending": "clean", "minutes": 30.0}]
    crashes = s.get("/api/blackbox/crashes").get_json()["crashes"]
    assert [c["boot"] for c in crashes] == [JOURNAL_CRASH] and crashes[0]["recorded"] is True and crashes[0]["minutes"] == 5.0
    h = s.get("/api/history?range=6h").get_json()
    assert h["crashes"] == [{"t": T - 3300, "boot": JOURNAL_CRASH, "minutes": 5.0}]


def test_an_older_journalctl_lists_the_boots_as_text(start_service):
    first, last = time.localtime(T - 3600), time.localtime(T - 3300)
    fmt = "%Y-%m-%d %H:%M:%S"
    text = f"-1 {JOURNAL_CRASH} Mon {time.strftime(fmt, first)} UTC\u2014Mon {time.strftime(fmt, last)} UTC"
    fake_journalctl("case \"$*\" in *json*) printf '%s\\n' 'Unknown output format' ;; *) printf '%s\\n' '" + text + "' ;; esac")
    s = start_service({"COOLPILOT_DATA_DIR": journal_folder()}).client
    got = s.get("/api/diag/crashes").get_json()["boots"]
    assert got == [{"index": -1, "boot_id": JOURNAL_CRASH, "start": T - 3600, "end": T - 3300, "ending": "crash", "minutes": 5.0}]


def test_a_journal_that_cannot_be_read_ends_nothing_badly(start_service):
    fake_journalctl("printf '%s\\n' '[]'")
    s = start_service({"COOLPILOT_DATA_DIR": journal_folder()}).client
    assert s.get("/api/diag/crashes").get_json()["boots"] == []
    assert s.get("/api/blackbox/crashes").get_json()["crashes"] == []
