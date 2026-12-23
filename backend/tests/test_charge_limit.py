"""Charge to 100% once, and the limit surviving a reboot."""
from conftest import BATTERY, ROOT, read, w


def test_charge_full_once_lifts_and_restores(client):
    from coolpilot.tuning import charge_limit
    client.post("/api/settings/charge_limit", json={"value": 80})
    st = client.post("/api/battery/full-once", json={"enabled": True}).get_json()
    assert st["active"] and st["back_to"] == 80
    assert read(f"{BATTERY}/charge_control_end_threshold") == "100"
    w(f"{BATTERY}/capacity", 97)
    assert charge_limit.tick() is None                          # not full yet
    w(f"{BATTERY}/capacity", 100)
    assert charge_limit.tick() == "full"
    assert read(f"{BATTERY}/charge_control_end_threshold") == "80"
    assert client.get("/api/battery/full-once").get_json()["last"]["reason"] == "full"


def test_charge_full_once_survives_reapply_and_times_out(client):
    import time
    from coolpilot.tuning import charge_limit, profiles
    client.post("/api/stability", json={"enabled": True})             # Stability sets 80 %
    assert read(f"{BATTERY}/charge_control_end_threshold") == "80"
    client.post("/api/battery/full-once", json={"enabled": True})
    profiles.apply_boot(reapply=True)                                  # e.g. charger plugged in
    assert read(f"{BATTERY}/charge_control_end_threshold") == "100"
    assert charge_limit.tick(now=time.time() + 25 * 3600) == "timeout"
    assert read(f"{BATTERY}/charge_control_end_threshold") == "80"        # back to Stability's limit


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
    import os
    os.remove(os.path.join(ROOT, BATTERY, "charge_control_end_threshold"))
    r = client.post("/api/battery/full-once", json={"enabled": True})
    assert r.status_code == 400 and "doesn't support" in r.get_json()["error"]


def test_charge_limit_set_by_hand_survives_a_cold_boot(client):
    """Was resetting to 100% on every reboot unless the user also had a boot
    profile set - charge_limit had no persistence of its own, unlike fan mode."""
    from coolpilot.tuning import config_store, profiles
    client.post("/api/settings/charge_limit", json={"value": 80})
    assert config_store.config().get("boot_profile") is None  # no boot profile - nothing else would apply it
    w(f"{BATTERY}/charge_control_end_threshold", 100)  # the firmware forgot it, like a real cold boot
    results = profiles.apply_boot()
    assert results["charge_limit"] == "ok"
    assert read(f"{BATTERY}/charge_control_end_threshold") == "80"


def test_charge_limit_from_a_profile_also_sticks_but_not_from_an_unrelated_one(client):
    from coolpilot.tuning import config_store, profiles
    client.post("/api/settings/charge_limit", json={"value": 60})
    client.post("/api/profiles", json={"name": "Trip", "description": ""})  # snapshots charge_limit=60
    client.post("/api/profiles/Quiet/apply")  # doesn't mention charge_limit - leaves it alone
    assert config_store.config().get("charge_limit_boot") == 60
    assert read(f"{BATTERY}/charge_control_end_threshold") == "60"

    client.post("/api/settings/charge_limit", json={"value": 100})  # pick a different value by hand
    client.post("/api/profiles/Trip/apply")  # Trip's saved 60% overrides the hand-picked one, and sticks
    assert config_store.config().get("charge_limit_boot") == 60
    assert read(f"{BATTERY}/charge_control_end_threshold") == "60"

    w(f"{BATTERY}/charge_control_end_threshold", 100)  # the firmware forgot it, like a real cold boot
    profiles.apply_boot()
    assert read(f"{BATTERY}/charge_control_end_threshold") == "60"


def test_charge_limit_boot_defers_to_charge_once_and_stability(client):
    from coolpilot.tuning import charge_limit, config_store
    client.post("/api/settings/charge_limit", json={"value": 70})
    client.post("/api/battery/full-once", json={"enabled": True})
    assert charge_limit.enforce_boot_limit() == {}                     # "100% once" wins, untouched
    assert read(f"{BATTERY}/charge_control_end_threshold") == "100"
    client.post("/api/battery/full-once", json={"enabled": False})

    client.post("/api/stability", json={"enabled": True})         # Stability manages charge_limit
    assert charge_limit.enforce_boot_limit() == {}                     # Stability's own apply() already did it
    assert read(f"{BATTERY}/charge_control_end_threshold") == "80"    # Stability's recommended value
    client.post("/api/stability", json={"enabled": False})
    assert read(f"{BATTERY}/charge_control_end_threshold") == "70"    # back to the hand-picked limit
    assert config_store.config().get("charge_limit_boot") == 70       # untouched by Stability turning on/off


def test_factory_reset_forgets_the_charge_limit(client):
    from conftest import BATTERY, read
    from coolpilot.tuning import config_store, profiles
    client.post("/api/settings/charge_limit", json={"value": 60})
    client.post("/api/reset", json={})
    assert not config_store.config().get("charge_limit_boot")
    profiles.apply_boot()
    assert read(f"{BATTERY}/charge_control_end_threshold") == "100"
