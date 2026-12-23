"""Saved and built-in profiles, factory defaults and factory reset."""
from conftest import ARM, FAN_HWMON, read, use_battery_limits, w


def test_save_apply_delete_user_profile(client):
    client.post("/api/settings/charge_limit", json={"value": 60})
    assert client.post("/api/profiles", json={"name": "Mine"}).status_code == 200
    client.post("/api/settings/charge_limit", json={"value": 100})
    assert client.post("/api/profiles/Mine/apply").status_code == 200
    assert read("sys/class/power_supply/BAT1/charge_control_end_threshold") == "60"
    assert client.delete("/api/profiles/Mine").status_code == 200
    assert client.post("/api/profiles/Mine/apply").status_code == 404


def test_builtin_protected(client):
    assert client.delete("/api/profiles/Stability").status_code == 400
    assert client.post("/api/profiles", json={"name": "Stability"}).status_code == 400


def test_boot_profile(client):
    from coolpilot.tuning import config_store, profiles
    client.post("/api/profiles/Quiet/boot", json={"enabled": True})
    assert config_store.config()["boot_profile"] == "Quiet"
    results = profiles.apply_boot()
    assert results["platform_profile"] == "ok"
    assert read("sys/firmware/acpi/platform_profile") == "quiet"


def test_factory_defaults(client):
    client.post("/api/profiles/Stability/apply")
    client.post("/api/fans/1", json={"custom": True})
    client.post("/api/profiles/Factory defaults/apply")
    assert read(f"{ARM}/ppt_pl1_spl/current_value") == "80"
    assert read("sys/devices/system/cpu/cpu0/cpufreq/scaling_max_freq") == "4553000"
    assert read("sys/class/hwmon/hwmon9/pwm1_enable") == "2"


def test_profile_values_clamped_to_battery_range(client):
    from coolpilot.tuning import profiles
    res = profiles.apply_settings({"ppt_pl1": 80, "ppt_pl3": 80})
    assert res["ppt_pl1"] == "ok"
    use_battery_limits()
    res = profiles.apply_settings({"ppt_pl1": 80, "ppt_pl3": 80, "gpu_dynamic_boost": 25})
    assert res["ppt_pl1"] == "ok: limited to 65W on battery"
    assert read(f"{ARM}/ppt_pl1_spl/current_value") == "65"
    assert res["gpu_dynamic_boost"].startswith("skipped")


def test_reapply_uses_last_applied_profile(client):
    from coolpilot.tuning import profiles
    client.post("/api/profiles/Quiet/boot", json={"enabled": True})
    client.post("/api/profiles/Performance/apply")
    client.post("/api/settings/platform_profile", json={"value": "balanced"})  # manual change clears active
    assert profiles.apply_boot(reapply=True)["platform_profile"] == "ok"
    assert read("sys/firmware/acpi/platform_profile") == "quiet"            # fell back to boot profile
    client.post("/api/profiles/Performance/apply")
    profiles.apply_boot(reapply=True)
    assert read("sys/firmware/acpi/platform_profile") == "performance"      # last applied wins


def test_factory_defaults_match_the_os_boot_values(client, monkeypatch):
    """Factory defaults puts EPP and the minimum clock back where the OS leaves them at boot."""
    from coolpilot.hw import sysfs
    for c in sysfs.glob_rel("sys/devices/system/cpu/cpu*/cpufreq"):
        w(f"{c}/amd_pstate_lowest_nonlinear_freq", 1105800)
    assert sysfs.SETTINGS["cpu_min_mhz"].default() == 1105
    assert sysfs.SETTINGS["epp"].default() == "balance_performance"  # no power-profiles-daemon
    monkeypatch.setattr(sysfs.shutil, "which", lambda name: "/usr/bin/" + name)
    cases = [("balanced", 0, "balance_power"), ("balanced", 1, "balance_performance"),
             ("performance", 1, "performance"), ("quiet", 0, "power")]
    for prof, ac, epp in cases:
        w("sys/firmware/acpi/platform_profile", prof)
        w("sys/class/power_supply/ACAD/online", ac)
        assert sysfs.SETTINGS["epp"].default() == epp, (prof, ac)


def test_factory_reset_everything(client):
    from coolpilot.tuning import config_store, profiles, stability
    client.post("/api/settings/charge_limit", json={"value": 60})
    client.post("/api/profiles", json={"name": "Mine"})
    client.post("/api/stability/config", json={"items": {"cpu_max_mhz": {"value": 2000}}})
    client.post("/api/stability", json={"enabled": True})
    client.post("/api/stability/boot", json={"enabled": True})
    client.post("/api/fans/mode", json={"mode": "stability"})
    r = client.post("/api/reset", json={})
    assert r.status_code == 200
    assert all(profiles.is_ok(v) for v in r.get_json()["results"].values())
    assert read("sys/firmware/acpi/platform_profile") == "balanced"
    assert read(f"{ARM}/ppt_pl1_spl/current_value") == "80"
    assert read("sys/devices/system/cpu/cpu0/cpufreq/boost") == "1"
    assert read("sys/devices/system/cpu/cpu0/cpufreq/scaling_max_freq") == "4553000"
    assert read("sys/class/power_supply/BAT1/charge_control_end_threshold") == "100"
    assert read(f"{FAN_HWMON}/pwm1_enable") == "2"
    cfg = config_store.config()
    assert not stability.is_on() and cfg["boot_profile"] is None and cfg["fan_mode"] == "default"
    assert not any(i["customized"] for i in stability.state()["items"])
    names = [p["name"] for p in client.get("/api/profiles").get_json()["profiles"]]
    assert "Mine" in names                                   # kept by default
    client.post("/api/reset", json={"delete_profiles": True})
    names = [p["name"] for p in client.get("/api/profiles").get_json()["profiles"]]
    assert "Mine" not in names


def test_gaming_mode_uses_the_highest_allowed_limits(client):
    from coolpilot.hw import fans
    client.post("/api/stability", json={"enabled": True})
    res = client.post("/api/profiles/Gaming/apply").get_json()["results"]
    assert read("sys/firmware/acpi/platform_profile") == "performance"
    assert read("sys/devices/system/cpu/cpu0/cpufreq/boost") == "1"
    assert read(f"{ARM}/ppt_pl1_spl/current_value") == "80" and res["ppt_pl1"] == "ok"
    assert read(f"{ARM}/nv_dynamic_boost/current_value") == "25"
    assert read(f"{ARM}/nv_temp_target/current_value") == "87"
    assert read("sys/class/hwmon/hwmon9/pwm1_enable") == "1"
    assert read("sys/class/hwmon/hwmon9/pwm1_auto_point1_pwm") == str(fans.PRESETS["cool"][0][1])
    assert client.get("/api/stability").get_json()["on"] is False       # Gaming ends Stability mode


def test_gaming_mode_on_battery(client):
    from coolpilot.tuning import profiles
    use_battery_limits()
    res = client.post("/api/profiles/Gaming/apply").get_json()["results"]
    assert read(f"{ARM}/ppt_pl1_spl/current_value") == "65"               # battery maximum
    assert res["gpu_dynamic_boost"].startswith("skipped")               # locked to 0 W on battery
    assert all(profiles.is_ok(v) for v in res.values()), res


def test_factory_defaults_follow_the_charger(client):
    from coolpilot.tuning import profiles
    client.post("/api/reset", json={})                                   # on battery in the fake tree
    assert read("sys/firmware/acpi/platform_profile") == "balanced"
    w("sys/class/power_supply/ACAD/online", 1)                           # plug in
    profiles.apply_boot(reapply=True)                                    # what the udev rule triggers
    assert read("sys/firmware/acpi/platform_profile") == "performance"
    w("sys/class/power_supply/ACAD/online", 0)                           # unplug
    profiles.apply_boot(reapply=True)
    assert read("sys/firmware/acpi/platform_profile") == "balanced"
