"""Stability mode: on/off, what it includes, and its page sections."""
from conftest import ARM, read, use_battery_limits


def test_stability_on_and_off(client):
    r = client.post("/api/stability", json={"enabled": True})
    assert r.status_code == 200
    res = r.get_json()["results"]
    assert res["cpu_boost"] == "ok" and res["ppt_pl1"] == "ok"
    assert read("sys/firmware/acpi/platform_profile") == "quiet"
    assert read("sys/devices/system/cpu/cpu0/cpufreq/scaling_max_freq") == "3000000"
    assert read(f"{ARM}/ppt_pl1_spl/current_value") == "35"
    assert read("sys/class/power_supply/BAT1/charge_control_end_threshold") == "80"

    client.post("/api/stability", json={"enabled": False})
    assert read("sys/firmware/acpi/platform_profile") == "balanced"
    assert read(f"{ARM}/ppt_pl1_spl/current_value") == "80"
    assert read("sys/devices/system/cpu/cpu0/cpufreq/boost") == "1"


def test_stability_on_battery_has_no_failures(client):
    from coolpilot.tuning import profiles
    use_battery_limits()
    res = client.post("/api/stability", json={"enabled": True}).get_json()["results"]
    assert all(profiles.is_ok(v) for v in res.values()), res
    assert res["gpu_dynamic_boost"].startswith("skipped: fixed at 0W")
    assert read(f"{ARM}/nv_dynamic_boost/current_value") == "0"      # untouched
    assert read(f"{ARM}/nv_temp_target/current_value") == "75"       # MIN on this range
    assert read(f"{ARM}/ppt_pl1_spl/current_value") == "35"


def test_stability_on_charger_uses_minimum_gpu_boost(client):
    client.post("/api/stability", json={"enabled": True})
    assert read(f"{ARM}/nv_dynamic_boost/current_value") == "5"


def _state(client):
    return client.get("/api/stability").get_json()


def _item(state, key):
    return next(i for i in state["items"] if i["key"] == key)


def test_stability_excluded_item_not_applied(client):
    r = client.post("/api/stability/config", json={"items": {"charge_limit": {"enabled": False}}})
    assert r.status_code == 200
    client.post("/api/stability", json={"enabled": True})
    assert read("sys/class/power_supply/BAT1/charge_control_end_threshold") == "100"
    assert read("sys/firmware/acpi/platform_profile") == "quiet"
    st = _state(client)
    assert st["on"] and _item(st, "charge_limit")["status"] == "off"
    assert _item(st, "platform_profile")["status"] == "applied"


def test_stability_changes_apply_live_and_disabling_restores(client):
    client.post("/api/stability", json={"enabled": True})
    assert read(f"{ARM}/ppt_pl1_spl/current_value") == "35"
    client.post("/api/stability/config", json={"items": {"cpu_max_mhz": {"value": 2500}}})
    assert read("sys/devices/system/cpu/cpu0/cpufreq/scaling_max_freq") == "2500000"
    client.post("/api/stability/config", json={"items": {"ppt_pl1": {"enabled": False}}})
    assert read(f"{ARM}/ppt_pl1_spl/current_value") == "80"   # back to before-Stability value
    assert read(f"{ARM}/ppt_pl2_sppt/current_value") == "45"  # others untouched


def test_stability_reset_item_and_all(client):
    client.post("/api/stability/config", json={"items": {"cpu_max_mhz": {"value": 2000}, "epp": {"enabled": False}}})
    st = _state(client)
    assert _item(st, "cpu_max_mhz")["customized"] and _item(st, "epp")["customized"]
    st = client.post("/api/stability/reset", json={"key": "cpu_max_mhz"}).get_json()["state"]
    assert _item(st, "cpu_max_mhz")["value"] == 3000 and _item(st, "epp")["customized"]
    st = client.post("/api/stability/reset", json={}).get_json()["state"]
    assert not any(i["customized"] for i in st["items"])


def test_stability_survives_manual_change_and_off_restores_only_managed(client):
    client.post("/api/stability/config", json={"items": {"charge_limit": {"enabled": False}}})
    client.post("/api/stability", json={"enabled": True})
    client.post("/api/settings/cpu_max_mhz", json={"value": 3500})   # manual tweak
    client.post("/api/settings/charge_limit", json={"value": 60})    # not managed by Stability
    st = _state(client)
    assert st["on"] is True and _item(st, "cpu_max_mhz")["status"] == "different"
    client.post("/api/stability", json={"enabled": False})
    assert read("sys/devices/system/cpu/cpu0/cpufreq/scaling_max_freq") == "3100000"  # restored
    assert read("sys/class/power_supply/BAT1/charge_control_end_threshold") == "60"   # left alone
    assert _state(client)["on"] is False


def test_stability_switches_fans_by_default(client):
    from coolpilot.hw import fans
    client.post("/api/stability", json={"enabled": True})
    assert read("sys/class/hwmon/hwmon9/pwm1_enable") == "1"
    assert read("sys/class/hwmon/hwmon9/pwm1_auto_point1_pwm") == str(fans.PRESETS["stability"][0][1])
    assert _state(client)["fans"]["status"] == "applied"
    client.post("/api/stability", json={"enabled": False})
    assert read("sys/class/hwmon/hwmon9/pwm1_enable") == "2"  # back to the Fans page mode (Default)


def test_stability_fan_option(client):
    from coolpilot.hw import fans
    client.post("/api/stability/config", json={"fans": {"enabled": True, "preset": "cool"}})
    client.post("/api/stability", json={"enabled": True})
    assert read("sys/class/hwmon/hwmon9/pwm1_enable") == "1"
    assert read("sys/class/hwmon/hwmon9/pwm2_auto_point1_pwm") == str(fans.PRESETS["cool"][0][1])
    assert _state(client)["fans"]["status"] == "applied"
    client.post("/api/stability/config", json={"fans": {"enabled": False}})
    assert read("sys/class/hwmon/hwmon9/pwm1_enable") == "2"  # back to firmware auto


def test_stability_config_validation(client):
    bad = [{"items": {"nope": {"enabled": True}}},
           {"items": {"cpu_max_mhz": {"value": 99999}}},
           {"items": {"platform_profile": {"value": "turbo"}}},
           {"items": {"cpu_boost": {"enabled": "yes"}}},
           {"items": {"ppt_pl1": {"value": 999}}},
           {"fans": {"preset": "hurricane"}}]
    for body in bad:
        assert client.post("/api/stability/config", json=body).status_code == 400, body
    ok = client.post("/api/stability/config", json={"items": {"ppt_pl1": {"value": "__min__"}}})
    assert ok.status_code == 200


def test_stability_boot_toggle_and_counts(client):
    st = client.post("/api/stability/boot", json={"enabled": True}).get_json()
    assert st["boot"] is True
    assert st["enabled_count"] == st["total_count"]  # everything on by default, fans included
    assert client.post("/api/stability/boot", json={"enabled": False}).get_json()["boot"] is False


def test_stability_status_firmware_on_battery(client):
    use_battery_limits()
    client.post("/api/stability", json={"enabled": True})
    st = _state(client)
    assert _item(st, "gpu_dynamic_boost")["status"] == "firmware"
    assert st["power_source"] == "on battery"


def test_stability_on_from_older_install_is_recognised(client):
    from coolpilot.tuning import config_store
    config_store.update_config(active_profile="Stability")  # what the previous version stored
    assert client.get("/api/stability").get_json()["on"] is True


def _section(state, sid):
    return next(x for x in state["sections"] if x["id"] == sid)


def test_section_default_puts_factory_values_back(client):
    client.post("/api/stability", json={"enabled": True})
    assert read(f"{ARM}/nv_temp_target/current_value") == "75"
    r = client.post("/api/stability/section", json={"section": "gpu", "mode": "default"}).get_json()
    assert read(f"{ARM}/nv_temp_target/current_value") == "87"       # factory
    assert read(f"{ARM}/nv_dynamic_boost/current_value") == "25"     # factory
    assert read(f"{ARM}/ppt_pl1_spl/current_value") == "35"          # other sections untouched
    st = r["state"]
    assert _section(st, "gpu")["mode"] == "default" and _section(st, "limits")["mode"] == "stability"
    assert st["on"] is True
    client.post("/api/stability", json={"enabled": False})
    assert read(f"{ARM}/nv_temp_target/current_value") == "87"       # stays factory after turning off


def test_section_stability_reincludes_and_applies(client):
    client.post("/api/stability", json={"enabled": True})
    client.post("/api/stability/section", json={"section": "cpu", "mode": "default"})
    assert read("sys/devices/system/cpu/cpu0/cpufreq/boost") == "1"
    assert read("sys/devices/system/cpu/cpu0/cpufreq/scaling_max_freq") == "4553000"
    client.post("/api/stability/section", json={"section": "cpu", "mode": "stability"})
    assert read("sys/devices/system/cpu/cpu0/cpufreq/boost") == "0"
    assert read("sys/devices/system/cpu/cpu0/cpufreq/scaling_max_freq") == "3000000"


def test_section_default_works_while_stability_is_off(client):
    client.post("/api/settings/charge_limit", json={"value": 60})
    client.post("/api/stability/section", json={"section": "battery", "mode": "default"})
    assert read("sys/class/power_supply/BAT1/charge_control_end_threshold") == "100"
    st = client.post("/api/stability/section", json={"section": "battery", "mode": "stability"}).get_json()["state"]
    assert read("sys/class/power_supply/BAT1/charge_control_end_threshold") == "100"  # applies only when on
    assert _section(st, "battery")["mode"] == "stability" and st["on"] is False


def test_section_mixed_and_heat_default_keeps_other_limits(client):
    client.post("/api/stability/config", json={"items": {"epp": {"enabled": False}}})
    assert _section(client.get("/api/stability").get_json(), "cpu")["mode"] == "mixed"
    client.post("/api/stability", json={"enabled": True})
    client.post("/api/stability/section", json={"section": "heat", "mode": "default"})
    assert read("sys/firmware/acpi/platform_profile") == "balanced"
    assert read(f"{ARM}/ppt_pl1_spl/current_value") == "35"         # re-applied after the mode change


def test_section_fans_default_and_stability(client):
    client.post("/api/fans/mode", json={"mode": "stability"})
    client.post("/api/stability/section", json={"section": "fans", "mode": "default"})
    assert read("sys/class/hwmon/hwmon9/pwm1_enable") == "2"
    assert client.get("/api/fans").get_json()["mode"] == "default"
    client.post("/api/stability", json={"enabled": True})
    client.post("/api/stability/section", json={"section": "fans", "mode": "stability"})
    assert read("sys/class/hwmon/hwmon9/pwm1_enable") == "1"


def test_section_validation(client):
    assert client.post("/api/stability/section", json={"section": "gpu", "mode": "turbo"}).status_code == 400
    assert client.post("/api/stability/section", json={"section": "wifi", "mode": "default"}).status_code == 400
