"""Backup and restore."""
from faketree import BATTERY, config, read, w, write_config


def test_backup_roundtrip(client):
    client.post("/api/profiles", json={"name": "Lectures", "description": "quiet"})
    client.post("/api/stability/config", json={"items": {"cpu_max_mhz": {"value": 2500}}})
    client.post("/api/alerts", json={"items": {"cpu_hot": {"threshold": 88}}})
    client.post("/api/profiles/Lectures/boot", json={"enabled": True})
    write_config(charge_full_once={"since": 1})
    data = client.get("/api/backup").get_json()
    assert data["format"] == "coolpilot-backup" and "Lectures" in data["profiles"]
    assert "charge_full_once" not in data["preferences"]
    assert "_before_stability" not in data["profiles"]

    client.post("/api/reset", json={"delete_profiles": True})
    client.post("/api/alerts", json={"items": {"cpu_hot": {"threshold": 95}}})
    info = client.post("/api/backup/inspect", json={"data": data}).get_json()
    assert info["profiles"] == ["Lectures"] and info["warnings"] == []
    r = client.post("/api/backup/restore", json={"data": data}).get_json()
    assert r["restored"] == ["profiles", "stability", "preferences"]
    names = [p["name"] for p in client.get("/api/profiles").get_json()["profiles"]]
    assert "Lectures" in names
    stab = {i["key"]: i for i in client.get("/api/stability").get_json()["items"]}
    assert stab["cpu_max_mhz"]["value"] == 2500
    assert {i["kind"]: i for i in client.get("/api/alerts").get_json()["items"]}["cpu_hot"]["threshold"] == 88
    assert config()["boot_profile"] == "Lectures"


def test_restore_turns_stability_on_like_the_backup(client):
    client.post("/api/stability", json={"enabled": True})
    data = client.get("/api/backup").get_json()
    client.post("/api/stability", json={"enabled": False})
    assert read("sys/firmware/acpi/platform_profile") == "balanced"
    client.post("/api/backup/restore", json={"data": data})
    assert client.get("/api/stability").get_json()["on"] is True
    assert read("sys/firmware/acpi/platform_profile") == "quiet"
    client.post("/api/stability", json={"enabled": False})         # and it can still restore
    assert read("sys/firmware/acpi/platform_profile") == "balanced"


def test_restore_only_some_parts(client):
    client.post("/api/profiles", json={"name": "Mine"})
    client.post("/api/alerts", json={"enabled": False})
    data = client.get("/api/backup").get_json()
    client.post("/api/reset", json={"delete_profiles": True})
    client.post("/api/alerts", json={"enabled": True})
    client.post("/api/backup/restore", json={"data": data, "parts": ["profiles"]})
    assert "Mine" in [p["name"] for p in client.get("/api/profiles").get_json()["profiles"]]
    assert client.get("/api/alerts").get_json()["enabled"] is True   # preferences not touched
    assert client.post("/api/backup/restore", json={"data": data, "parts": []}).status_code == 400


def test_backup_rejects_bad_files_and_drops_bad_values(client):
    for bad in (None, {"format": "other"}, {"format": "coolpilot-backup", "version": 99}, [1, 2]):
        assert client.post("/api/backup/inspect", json={"data": bad}).status_code == 400, bad
    data = {"format": "coolpilot-backup", "version": 1, "profiles": {
        "Good": {"settings": {"platform_profile": "quiet", "ppt_pl1": 40, "cpu_boost": False, "epp": "__default__"}},
        "Bad values": {"settings": {"ppt_pl1": "lots", "made_up": 1, "cpu_boost": "yes"},
                       "fans": {"1": {"custom": True, "points": [[1, 2]]}}},
        "Stability": {"settings": {}}, "_hidden": {"settings": {}}},
        "stability": {"items": {"cpu_max_mhz": {"value": -5, "enabled": False}, "nope": {}}},
        "preferences": {"boot_profile": "Missing one", "fan_mode": "turbo", "alerts": {"items": {"cpu_hot": {"threshold": 1}}}}}
    info = client.post("/api/backup/inspect", json={"data": data}).get_json()
    assert info["profiles"] == ["Bad values", "Good"]
    text = " | ".join(info["warnings"])
    for bit in ("ppt_pl1 skipped", "made_up skipped", "cpu_boost skipped", "fan 1 skipped", "built-in profile",
                "invalid name", "cpu_max_mhz value skipped", "unknown item nope", "alerts skipped"):
        assert bit in text, bit
    r = client.post("/api/backup/restore", json={"data": data}).get_json()
    assert any("isn't on this laptop" in w for w in r["warnings"])
    good = next(p for p in client.get("/api/profiles").get_json()["profiles"] if p["name"] == "Good")
    assert good["settings"] == {"platform_profile": "quiet", "ppt_pl1": 40, "cpu_boost": False, "epp": "__default__"}


def test_charge_limit_keyboard_and_night_light_are_backed_up(client):
    limit = f"{BATTERY}/charge_control_end_threshold"
    night = {"mode": "permanent", "permanent_temp": 3500}
    client.post("/api/settings/charge_limit", json={"value": 70})
    client.post("/api/keyboard", json={"mode": "breathing", "rgb": [1, 2, 3], "speed": 1})
    write_config(nightlight={**config().get("nightlight", {}), **night})
    data = client.get("/api/backup").get_json()
    saved_night = data["preferences"]["nightlight"]
    assert saved_night["mode"] == "permanent"

    import os
    from faketree import CONF
    os.remove(os.path.join(CONF, "config.json"))
    w(limit, 100)
    w("sys/class/leds/asus::kbd_backlight/kbd_rgb_mode", "")
    r = client.post("/api/backup/restore", json={"data": data}).get_json()      # no desktop session here
    assert r["warnings"] == [] and r["results"]["nightlight"].startswith("skipped")
    assert read(limit) == "70"
    assert read("sys/class/leds/asus::kbd_backlight/kbd_rgb_mode") == "1 1 1 2 3 1"
    cfg = config()
    assert cfg["charge_limit_boot"] == 70 and cfg["nightlight"]["mode"] == "permanent" and cfg["nightlight"]["permanent_temp"] == 3500
    assert cfg["keyboard_rgb"] == {"mode": "breathing", "rgb": [1, 2, 3], "speed": 1}
    # switching the night light right away when a desktop session exists is tested in test_night_light.py


def test_restored_charge_limit_survives_stability_mode(client):
    limit = f"{BATTERY}/charge_control_end_threshold"
    client.post("/api/settings/charge_limit", json={"value": 70})
    client.post("/api/stability", json={"enabled": True})
    data = client.get("/api/backup").get_json()
    client.post("/api/reset", json={})
    client.post("/api/backup/restore", json={"data": data})
    assert read(limit) == "80"          # Stability mode's own limit
    client.post("/api/stability", json={"enabled": False})
    assert read(limit) == "70"


def test_bad_device_settings_are_left_out(client):
    bad = {"charge_limit_boot": "lots", "keyboard_rgb": {"mode": ["x"], "rgb": [1, 2, 3]},
           "nightlight": {"mode": "permanent", "permanent_temp": 1}}
    data = {"format": "coolpilot-backup", "version": 1, "preferences": bad}
    info = client.post("/api/backup/inspect", json={"data": data}).get_json()
    assert info["preferences"] == [] and len(info["warnings"]) == 3


def test_a_backup_from_before_the_black_box_was_removed_still_restores(client):
    """Older versions wrote these too: they are left out without a word, and the rest is taken."""
    client.post("/api/alerts", json={"items": {"cpu_hot": {"threshold": 88}}})
    data = client.get("/api/backup").get_json()
    data["preferences"].update(blackbox=False, report_symptoms="It freezes when moved.")
    data["preferences"]["alerts"]["items"]["crash"] = {"enabled": False}
    client.post("/api/reset", json={})
    client.post("/api/alerts", json={"items": {"cpu_hot": {"threshold": 95}}})
    info = client.post("/api/backup/inspect", json={"data": data}).get_json()
    assert info["warnings"] == [] and "alerts" in info["preferences"]
    assert not {"blackbox", "report_symptoms"} & set(info["preferences"])
    assert client.post("/api/backup/restore", json={"data": data}).status_code == 200
    assert {i["kind"]: i for i in client.get("/api/alerts").get_json()["items"]}["cpu_hot"]["threshold"] == 88
    assert not {"blackbox", "report_symptoms"} & set(config())
