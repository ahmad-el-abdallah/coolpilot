"""Charge to 100% once, and the limit surviving a reboot."""
import os
import time

from faketree import BATTERY, ROOT, config, read, w, write_config


def wait_for(check, seconds=5):
    """The service looks at the battery every so often (COOLPILOT_CHARGE_CHECK_INTERVAL); wait for what it will do."""
    deadline = time.time() + seconds
    while time.time() < deadline:
        if check():
            return True
        time.sleep(0.05)
    return check()


def test_charge_full_once_lifts_and_restores(client):
    client.post("/api/settings/charge_limit", json={"value": 80})
    st = client.post("/api/battery/full-once", json={"enabled": True}).get_json()
    assert st["active"] and st["back_to"] == 80
    assert read(f"{BATTERY}/charge_control_end_threshold") == "100"
    w(f"{BATTERY}/capacity", 97)
    time.sleep(0.6)
    assert read(f"{BATTERY}/charge_control_end_threshold") == "100"   # not full yet
    assert client.get("/api/battery/full-once").get_json()["active"] is True
    w(f"{BATTERY}/capacity", 100)
    assert wait_for(lambda: read(f"{BATTERY}/charge_control_end_threshold") == "80")
    assert client.get("/api/battery/full-once").get_json()["last"]["reason"] == "full"


def test_charge_full_once_ends_after_its_time_even_if_the_battery_never_fills(client):
    """The 24 hours are kept as a time in the saved choices, so a service that was off for a day still ends it."""
    client.post("/api/settings/charge_limit", json={"value": 80})
    client.post("/api/battery/full-once", json={"enabled": True})
    w(f"{BATTERY}/capacity", 60)
    once = config()["charge_full_once"]
    write_config(charge_full_once={**once, "since": time.time() - 25 * 3600, "until": time.time() - 3600})
    assert wait_for(lambda: read(f"{BATTERY}/charge_control_end_threshold") == "80")
    st = client.get("/api/battery/full-once").get_json()
    assert st["active"] is False and st["last"]["reason"] == "timeout"


def test_charge_full_once_survives_reapply(client, apply_boot):
    client.post("/api/stability", json={"enabled": True})             # Stability sets 80 %
    assert read(f"{BATTERY}/charge_control_end_threshold") == "80"
    client.post("/api/battery/full-once", json={"enabled": True})
    apply_boot(reapply=True)                                           # e.g. charger plugged in
    assert read(f"{BATTERY}/charge_control_end_threshold") == "100"


def test_charge_full_once_cancel_and_manual_override(client):
    client.post("/api/settings/charge_limit", json={"value": 70})
    client.post("/api/battery/full-once", json={"enabled": True})
    client.post("/api/battery/full-once", json={"enabled": False})
    assert read(f"{BATTERY}/charge_control_end_threshold") == "70"
    client.post("/api/battery/full-once", json={"enabled": True})
    client.post("/api/settings/charge_limit", json={"value": 90})     # picking a limit by hand ends it
    st = client.get("/api/battery/full-once").get_json()
    assert st["active"] is False and read(f"{BATTERY}/charge_control_end_threshold") == "90"


def test_charge_full_once_without_charge_limit(client):
    os.remove(os.path.join(ROOT, BATTERY, "charge_control_end_threshold"))
    r = client.post("/api/battery/full-once", json={"enabled": True})
    assert r.status_code == 400 and "doesn't support" in r.get_json()["error"]


def test_charge_limit_set_by_hand_survives_a_cold_boot(client, apply_boot):
    """Was resetting to 100% on every reboot unless the user also had a boot
    profile set - charge_limit had no persistence of its own, unlike fan mode."""
    client.post("/api/settings/charge_limit", json={"value": 80})
    assert config().get("boot_profile") is None  # no boot profile - nothing else would apply it
    assert config()["charge_limit_boot"] == 80   # a saved key: going back to the Python version reads it
    w(f"{BATTERY}/charge_control_end_threshold", 100)  # the firmware forgot it, like a real cold boot
    apply_boot()
    assert read(f"{BATTERY}/charge_control_end_threshold") == "80"


def test_charge_limit_from_a_profile_also_sticks_but_not_from_an_unrelated_one(client, apply_boot):
    client.post("/api/settings/charge_limit", json={"value": 60})
    client.post("/api/profiles", json={"name": "Trip", "description": ""})  # snapshots charge_limit=60
    client.post("/api/profiles/Quiet/apply")  # doesn't mention charge_limit - leaves it alone
    assert config().get("charge_limit_boot") == 60
    assert read(f"{BATTERY}/charge_control_end_threshold") == "60"

    client.post("/api/settings/charge_limit", json={"value": 100})  # pick a different value by hand
    client.post("/api/profiles/Trip/apply")  # Trip's saved 60% overrides the hand-picked one, and sticks
    assert config().get("charge_limit_boot") == 60
    assert read(f"{BATTERY}/charge_control_end_threshold") == "60"

    w(f"{BATTERY}/charge_control_end_threshold", 100)  # the firmware forgot it, like a real cold boot
    apply_boot()
    assert read(f"{BATTERY}/charge_control_end_threshold") == "60"


def test_charge_limit_boot_defers_to_charge_once_and_stability(client, apply_boot):
    client.post("/api/settings/charge_limit", json={"value": 70})
    client.post("/api/battery/full-once", json={"enabled": True})
    apply_boot()                                                       # "100% once" wins, untouched
    assert read(f"{BATTERY}/charge_control_end_threshold") == "100"
    client.post("/api/battery/full-once", json={"enabled": False})

    client.post("/api/stability", json={"enabled": True})         # Stability manages charge_limit
    apply_boot(reapply=True)                                           # after sleep: Stability puts its own value back
    assert read(f"{BATTERY}/charge_control_end_threshold") == "80"    # Stability's recommended value
    client.post("/api/stability", json={"enabled": False})
    assert read(f"{BATTERY}/charge_control_end_threshold") == "70"    # back to the hand-picked limit
    assert config().get("charge_limit_boot") == 70                    # untouched by Stability turning on/off


def test_factory_reset_forgets_the_charge_limit(client, apply_boot):
    client.post("/api/settings/charge_limit", json={"value": 60})
    client.post("/api/reset", json={})
    assert not config().get("charge_limit_boot")
    apply_boot()
    assert read(f"{BATTERY}/charge_control_end_threshold") == "100"


def test_cold_boot_with_stability_not_set_for_boot_turns_it_off_and_restores_the_hand_picked_limit(client, apply_boot):
    client.post("/api/settings/charge_limit", json={"value": 70})
    client.post("/api/stability", json={"enabled": True})
    assert read(f"{BATTERY}/charge_control_end_threshold") == "80"
    w(f"{BATTERY}/charge_control_end_threshold", 100)  # the reboot reset the hardware
    apply_boot()
    assert read(f"{BATTERY}/charge_control_end_threshold") == "70"
    assert client.get("/api/stability").get_json()["on"] is False
