"""The black box's file is the stored format: the Python service has to be able to read what the C++ service wrote (and the other way round),
so the tables, their columns and the clean-shutdown marker are part of the contract. Each test has its own data folder."""
import json
import os
import sqlite3
import tempfile
import time

import pytest

import faketree

GOLDEN = os.path.join(os.path.dirname(os.path.abspath(__file__)), "golden", "blackbox_schema.json")
NOW_BOOT = "11111111222233334444555555555555"
FAST = {"COOLPILOT_BLACKBOX_INTERVAL": "0.1"}


@pytest.fixture
def data_dir():
    return tempfile.mkdtemp(prefix="coolpilot-contract-bbdata-")


def db(folder):
    return sqlite3.connect(os.path.join(folder, "blackbox.db"), timeout=10)


def wait_for(folder, query, seconds=10):
    end = time.time() + seconds
    while time.time() < end:
        try:
            con = db(folder)
            try:
                rows = con.execute(query).fetchall()
            finally:
                con.close()
            if rows and rows[0][0]:
                return rows
        except sqlite3.Error:
            pass
        time.sleep(0.1)
    raise AssertionError("nothing recorded: " + query)


def test_the_tables_are_the_ones_python_reads(start_service, data_dir):
    s = start_service({**FAST, "COOLPILOT_DATA_DIR": data_dir})
    wait_for(data_dir, "SELECT COUNT(*) FROM samples")
    s.stop()
    con = db(data_dir)
    try:
        got = {"journal_mode": con.execute("PRAGMA journal_mode").fetchone()[0]}
        for table in ("samples", "minutes", "crashes", "shutdowns"):
            got[table] = [list(r[1:]) for r in con.execute(f"PRAGMA table_info({table})")]
        got["indexes"] = sorted(r[0] for r in con.execute("SELECT name FROM sqlite_master WHERE type = 'index' AND name NOT LIKE 'sqlite_%'"))
        con.row_factory = sqlite3.Row
        row = dict(con.execute("SELECT * FROM samples ORDER BY ts LIMIT 1").fetchone())
    finally:
        con.close()
    if os.environ.get("COOLPILOT_CONTRACT_WRITE_GOLDEN"):
        with open(GOLDEN, "w") as f:
            json.dump(got, f, indent=1)
            f.write("\n")
    with open(GOLDEN) as f:
        assert got == json.load(f)
    # one recorded reading, as the fake machine reads
    assert row["boot"] == NOW_BOOT and row["cpu_temp"] == 55.0 and row["cpu_mhz"] == 1500.0
    assert row["fan1"] == 2800 and row["fan2"] == 2700 and row["bat_w"] == 20.0 and row["bat_v"] == 15.0
    assert row["bat_pct"] == 77 and row["ac"] == 0 and row["profile"] == "balanced" and row["stability"] == 0
    assert row["load1"] == 0.5 and isinstance(row["ts"], float) and abs(row["ts"] - time.time()) < 60
    assert row["gpu_temp"] is None and row["ssd_temp"] is None and row["ram_temp"] is None


def test_a_clean_stop_is_marked_and_a_kill_is_not(start_service, data_dir):
    env = {**FAST, "COOLPILOT_DATA_DIR": data_dir}
    s = start_service(env)
    wait_for(data_dir, "SELECT COUNT(*) FROM samples")
    s.stop()
    con = db(data_dir)
    assert [r[0] for r in con.execute("SELECT boot FROM shutdowns")] == [NOW_BOOT]
    assert con.execute("SELECT ts FROM shutdowns").fetchone()[0] == pytest.approx(time.time(), abs=60)
    con.close()
    s = start_service(env)      # running again in the same session: it can freeze again
    con = db(data_dir)
    assert con.execute("SELECT COUNT(*) FROM shutdowns").fetchone()[0] == 0
    con.close()
    s.kill()
    con = db(data_dir)
    assert con.execute("SELECT COUNT(*) FROM shutdowns").fetchone()[0] == 0
    con.close()


def test_the_apply_program_leaves_the_history_alone(apply_boot, start_service, data_dir):
    s = start_service({**FAST, "COOLPILOT_DATA_DIR": data_dir})
    wait_for(data_dir, "SELECT COUNT(*) FROM samples")
    s.stop()                                                      # a clean stop: this boot's marker is in the file
    before = {name: os.path.getsize(os.path.join(data_dir, name)) for name in os.listdir(data_dir)}
    apply_boot(env={"COOLPILOT_DATA_DIR": data_dir})              # the boot unit runs in this same boot, before the service starts
    apply_boot(reapply=True, env={"COOLPILOT_DATA_DIR": data_dir})
    assert {name: os.path.getsize(os.path.join(data_dir, name)) for name in os.listdir(data_dir)} == before
    con = db(data_dir)
    assert [r[0] for r in con.execute("SELECT boot FROM shutdowns")] == [NOW_BOOT]    # an apply that started the black box would have cleared it
    con.close()
