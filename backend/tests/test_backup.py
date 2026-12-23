"""Backup and restore."""
from conftest import read


def test_backup_roundtrip(client):
    from coolpilot.tuning import config_store
    client.post("/api/profiles", json={"name": "Lectures", "description": "quiet"})
    client.post("/api/stability/config", json={"items": {"cpu_max_mhz": {"value": 2500}}})
    client.post("/api/alerts", json={"items": {"cpu_hot": {"threshold": 88}}})
    client.post("/api/profiles/Lectures/boot", json={"enabled": True})
    config_store.update_config(charge_full_once={"since": 1}, crash_seen="e" * 32)
    data = client.get("/api/backup").get_json()
    assert data["format"] == "coolpilot-backup" and "Lectures" in data["profiles"]
    assert "charge_full_once" not in data["preferences"] and "crash_seen" not in data["preferences"]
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
    assert config_store.config()["boot_profile"] == "Lectures"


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
