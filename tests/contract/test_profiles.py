"""Saved and built-in profiles, factory defaults and factory reset."""
import json
import os

from faketree import ARM, CONF, FAN_HWMON, config, fake_tool, read, use_battery_limits, w


def _ok(v):
    return v.startswith("ok") or v.startswith("skipped") or v == "not supported"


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


def test_boot_profile(client, apply_boot):
    client.post("/api/profiles/Quiet/boot", json={"enabled": True})
    assert config()["boot_profile"] == "Quiet"
    assert apply_boot().returncode == 0
    assert read("sys/firmware/acpi/platform_profile") == "quiet"


def test_factory_defaults(client):
    client.post("/api/profiles/Stability/apply")
    client.post("/api/fans/1", json={"custom": True})
    client.post("/api/profiles/Factory defaults/apply")
    assert read(f"{ARM}/ppt_pl1_spl/current_value") == "80"
    assert read("sys/devices/system/cpu/cpu0/cpufreq/scaling_max_freq") == "4553000"
    assert read("sys/class/hwmon/hwmon9/pwm1_enable") == "2"


def _hot_profile():
    with open(os.path.join(CONF, "profiles.json"), "w") as f:
        json.dump({"Hot": {"settings": {"ppt_pl1": 80, "ppt_pl3": 80, "gpu_dynamic_boost": 25}}}, f)


def test_profile_values_clamped_to_battery_range(client):
    _hot_profile()
    res = client.post("/api/profiles/Hot/apply").get_json()["results"]
    assert res["ppt_pl1"] == "ok"
    use_battery_limits()
    res = client.post("/api/profiles/Hot/apply").get_json()["results"]
    assert res["ppt_pl1"] == "ok: limited to 65W on battery"
    assert read(f"{ARM}/ppt_pl1_spl/current_value") == "65"
    assert res["gpu_dynamic_boost"].startswith("skipped")


def test_reapply_uses_last_applied_profile(client, apply_boot):
    client.post("/api/profiles/Quiet/boot", json={"enabled": True})
    client.post("/api/profiles/Performance/apply")
    client.post("/api/settings/platform_profile", json={"value": "balanced"})  # manual change clears active
    assert apply_boot(reapply=True).returncode == 0
    assert read("sys/firmware/acpi/platform_profile") == "quiet"            # fell back to boot profile
    client.post("/api/profiles/Performance/apply")
    apply_boot(reapply=True)
    assert read("sys/firmware/acpi/platform_profile") == "performance"      # last applied wins


EPP = "sys/devices/system/cpu/cpu0/cpufreq/energy_performance_preference"


def test_factory_defaults_match_the_os_boot_values(client):
    """Factory defaults puts EPP and the minimum clock back where the OS leaves them at boot."""
    for c in range(16):
        w(f"sys/devices/system/cpu/cpu{c}/cpufreq/amd_pstate_lowest_nonlinear_freq", 1105800)
    client.post("/api/profiles/Factory defaults/apply")
    assert read("sys/devices/system/cpu/cpu0/cpufreq/scaling_min_freq") == "1105000"
    assert read(EPP) == "balance_performance"               # no power-profiles-daemon
    fake_tool("powerprofilesctl")
    # Factory defaults sets Turbo on the charger and Balanced on battery first, and the preference follows that
    for ac, epp in ((0, "balance_power"), (1, "performance")):
        w("sys/class/power_supply/ACAD/online", ac)
        client.post("/api/profiles/Factory defaults/apply")
        assert read(EPP) == epp, ac


def test_factory_reset_everything(client):
    client.post("/api/settings/charge_limit", json={"value": 60})
    client.post("/api/profiles", json={"name": "Mine"})
    client.post("/api/stability/config", json={"items": {"cpu_max_mhz": {"value": 2000}}})
    client.post("/api/stability", json={"enabled": True})
    client.post("/api/stability/boot", json={"enabled": True})
    client.post("/api/fans/mode", json={"mode": "stability"})
    r = client.post("/api/reset", json={})
    assert r.status_code == 200
    assert all(_ok(v) for v in r.get_json()["results"].values())
    assert read("sys/firmware/acpi/platform_profile") == "balanced"
    assert read(f"{ARM}/ppt_pl1_spl/current_value") == "80"
    assert read("sys/devices/system/cpu/cpu0/cpufreq/boost") == "1"
    assert read("sys/devices/system/cpu/cpu0/cpufreq/scaling_max_freq") == "4553000"
    assert read("sys/class/power_supply/BAT1/charge_control_end_threshold") == "100"
    assert read(f"{FAN_HWMON}/pwm1_enable") == "2"
    cfg = config()
    assert client.get("/api/stability").get_json()["on"] is False and cfg["boot_profile"] is None and cfg["fan_mode"] == "default"
    assert not any(i["customized"] for i in client.get("/api/stability").get_json()["items"])
    names = [p["name"] for p in client.get("/api/profiles").get_json()["profiles"]]
    assert "Mine" in names                                   # kept by default
    client.post("/api/reset", json={"delete_profiles": True})
    names = [p["name"] for p in client.get("/api/profiles").get_json()["profiles"]]
    assert "Mine" not in names


def test_gaming_mode_uses_the_highest_allowed_limits(client):
    presets = client.get("/api/fans").get_json()["presets"]
    client.post("/api/stability", json={"enabled": True})
    res = client.post("/api/profiles/Gaming/apply").get_json()["results"]
    assert read("sys/firmware/acpi/platform_profile") == "performance"
    assert read("sys/devices/system/cpu/cpu0/cpufreq/boost") == "1"
    assert read(f"{ARM}/ppt_pl1_spl/current_value") == "80" and res["ppt_pl1"] == "ok"
    assert read(f"{ARM}/nv_dynamic_boost/current_value") == "25"
    assert read(f"{ARM}/nv_temp_target/current_value") == "87"
    assert read("sys/class/hwmon/hwmon9/pwm1_enable") == "1"
    assert read("sys/class/hwmon/hwmon9/pwm1_auto_point1_pwm") == str(presets["cool"][0][1])
    assert client.get("/api/stability").get_json()["on"] is False       # Gaming ends Stability mode


def test_gaming_mode_on_battery(client):
    use_battery_limits()
    res = client.post("/api/profiles/Gaming/apply").get_json()["results"]
    assert read(f"{ARM}/ppt_pl1_spl/current_value") == "65"               # battery maximum
    assert res["gpu_dynamic_boost"].startswith("skipped")               # locked to 0 W on battery
    assert all(_ok(v) for v in res.values()), res


def test_factory_defaults_follow_the_charger(client, apply_boot):
    client.post("/api/reset", json={})                                   # on battery in the fake tree
    assert read("sys/firmware/acpi/platform_profile") == "balanced"
    w("sys/class/power_supply/ACAD/online", 1)                           # plug in
    apply_boot(reapply=True)                                    # what the udev rule triggers
    assert read("sys/firmware/acpi/platform_profile") == "performance"
    w("sys/class/power_supply/ACAD/online", 0)                           # unplug
    apply_boot(reapply=True)
    assert read("sys/firmware/acpi/platform_profile") == "balanced"


def test_epp_default_follows_the_mode_and_the_charger_with_power_profiles_daemon(client):
    """"Default" for the energy preference is what power-profiles-daemon would pick for the mode the profile sets."""
    fake_tool("powerprofilesctl")
    cases = [("balanced", 0, "balance_power"), ("balanced", 1, "balance_performance"),
             ("performance", 1, "performance"), ("quiet", 0, "power")]
    for mode, ac, epp in cases:
        with open(os.path.join(CONF, "profiles.json"), "w") as f:
            json.dump({"Pick": {"settings": {"platform_profile": mode, "epp": "__default__"}}}, f)
        w("sys/class/power_supply/ACAD/online", ac)
        client.post("/api/profiles/Pick/apply")
        assert read(EPP) == epp, (mode, ac)


def test_saved_profiles_are_listed_in_the_order_they_were_made(client):
    for name in ("Zed", "Alpha", "Middle"):
        client.post("/api/profiles", json={"name": name})
    names = [p["name"] for p in client.get("/api/profiles").get_json()["profiles"] if not p["builtin"]]
    assert names == ["Zed", "Alpha", "Middle"]


def test_an_encoded_slash_in_a_path_piece_never_matches(client):
    """%2F is not a way into another route or a file name: Flask matches nothing (404, or 405 where a catch-all route takes the page), and so must the C++ service."""
    assert client.post("/api/profiles", json={"name": "A/B"}).status_code == 200
    assert client.post("/api/profiles/A%2FB/apply").status_code in (404, 405)
    assert client.post("/api/profiles/A%2FB/boot", json={"enabled": True}).status_code in (404, 405)
    assert client.get("/api/profiles/..%2F..%2Fetc%2Fpasswd/apply").status_code in (404, 405)
