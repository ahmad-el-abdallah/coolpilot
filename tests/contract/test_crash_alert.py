"""The alert after a freeze: once for a recent crash, found when the service starts."""
import time

import faketree
from faketree import CRASH_BOOT, write_config

from test_crash_history import T, history_folder, seed, wait_kept


def recent(client, count=None, seconds=15):
    """The alerts so far. With `count`: wait until there are that many (Python raises it in its recorder thread, after it already answers).
    Without: wait until the history is caught up, then a moment for the alert to have been raised if it was going to be."""
    if count is None:
        wait_kept(client)
        time.sleep(0.5)
        return client.get("/api/alerts").get_json()["recent"]
    deadline = time.time() + seconds
    while time.time() < deadline:
        got = client.get("/api/alerts").get_json()["recent"]
        if len(got) >= count:
            return got
        time.sleep(0.05)
    return got


def test_a_recent_crash_raises_one_alert_and_a_restart_does_not_repeat_it(start_service):
    folder = history_folder()
    s = start_service({"COOLPILOT_DATA_DIR": folder})
    alerts = recent(s.client, 1)
    assert len(alerts) == 1
    a = alerts[0]
    assert a["kind"] == "crash" and a["title"] == "The laptop froze or restarted" and a["critical"] is True and a["sent"] is None
    assert a["id"] == f"crash-{int(a['ts'] * 1000)}" and abs(a["ts"] - time.time()) < 60
    when = time.strftime("%H:%M on %b %d", time.localtime(T - 3240))
    assert a["body"] == (f"It stopped unexpectedly at {when}. Open CoolPilot \u2192 History to see what the black box "
                         "recorded in its last 2 minutes.")
    assert faketree.config()["crash_alerted"] == CRASH_BOOT
    s.stop()
    s = start_service({"COOLPILOT_DATA_DIR": folder})
    assert len(recent(s.client)) == 1


def test_a_crash_the_person_already_saw_raises_nothing(start_service):
    write_config(crash_seen=CRASH_BOOT)
    s = start_service({"COOLPILOT_DATA_DIR": history_folder()})
    assert recent(s.client) == []


def test_it_stays_quiet_when_the_alert_is_switched_off(start_service):
    write_config(alerts={"items": {"crash": {"enabled": False}}})
    s = start_service({"COOLPILOT_DATA_DIR": history_folder()})
    assert recent(s.client) == [] and "crash_alerted" not in faketree.config()


def test_a_crash_from_days_ago_raises_nothing(start_service):
    import tempfile
    folder = tempfile.mkdtemp(prefix="coolpilot-contract-crash-")
    seed(folder, CRASH_BOOT, T - 86400 * 3, 31)
    s = start_service({"COOLPILOT_DATA_DIR": folder})
    assert recent(s.client) == []
    assert len(s.client.get("/api/blackbox/crashes").get_json()["crashes"]) == 1       # it is still in the history
