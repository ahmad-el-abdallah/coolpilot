"""Reading sensors and changing one hardware setting at a time."""
from conftest import ARM, read, use_battery_limits


def test_settings_listed(client):
    data = {s["key"]: s for s in client.get("/api/settings").get_json()}
    assert data["platform_profile"]["value"] == "balanced"
    assert data["platform_profile"]["choices"] == ["quiet", "balanced", "performance"]
    assert data["cpu_max_mhz"]["max"] == 4553
    assert data["ppt_pl2"]["min"] == 35
    assert "custom" not in data["epp"]["choices"]
    assert data["screen_brightness"]["available"] is False


def test_set_platform_profile(client):
    r = client.post("/api/settings/platform_profile", json={"value": "quiet"})
    assert r.status_code == 200
    assert read("sys/firmware/acpi/platform_profile") == "quiet"


def test_set_max_freq_writes_all_cpus_in_khz(client):
    assert client.post("/api/settings/cpu_max_mhz", json={"value": 2500}).status_code == 200
    for c in range(2):
        assert read(f"sys/devices/system/cpu/cpu{c}/cpufreq/scaling_max_freq") == "2500000"


def test_boost_off_writes_global_and_per_cpu(client):
    assert client.post("/api/settings/cpu_boost", json={"value": False}).status_code == 200
    assert read("sys/devices/system/cpu/cpufreq/boost") == "0"
    assert read("sys/devices/system/cpu/cpu1/cpufreq/boost") == "0"


def test_out_of_range_rejected(client):
    r = client.post("/api/settings/ppt_pl1", json={"value": 200})
    assert r.status_code == 400 and "above maximum" in r.get_json()["error"]
    assert read(f"{ARM}/ppt_pl1_spl/current_value") == "80"
    assert client.post("/api/settings/charge_limit", json={"value": 5}).status_code == 400
    assert client.post("/api/settings/platform_profile", json={"value": "turbo"}).status_code == 400
    assert client.post("/api/settings/cpu_max_mhz", json={"value": "2500"}).status_code == 400


def test_unknown_setting_rejected(client):
    r = client.post("/api/settings/../../etc/passwd", json={"value": 1})
    assert r.status_code in (400, 404, 405)  # never reaches a write
    assert client.post("/api/settings/nope", json={"value": 1}).status_code == 400


def test_sensors(client):
    s = client.get("/api/sensors").get_json()
    assert s["cpu"]["temp"] == 55.0
    assert s["battery"]["watts"] == 20.0 and s["battery"]["ac"] is False
    assert s["ram"]["total_gb"] == 15.3
    assert s["profile"] == "balanced"


def test_locked_setting_direct_change_explains(client):
    use_battery_limits()
    r = client.post("/api/settings/gpu_dynamic_boost", json={"value": 0})
    assert r.status_code == 400 and "plug in the charger" in r.get_json()["error"]
    s = {x["key"]: x for x in client.get("/api/settings").get_json()}
    assert s["gpu_dynamic_boost"]["locked"] is True and s["ppt_pl1"]["locked"] is False


def test_bad_input_is_the_callers_mistake(client):
    for r in (client.get("/api/processes?limit=many"), client.get("/api/processes?limit=-1"),
              client.post("/api/alerts", json=[1, 2]), client.post("/api/stability", json="on"),
              client.post("/api/alerts", json={"items": [1]}), client.post("/api/stability/reset", json={"key": [1]}),
              client.post("/api/stability/config", json={"items": 5}), client.post("/api/stability/config", json={"fans": "x"}),
              client.post("/api/docker/images/prune", json={"filters": 5}),
              client.post("/api/docker/containers/x/exec", json={"cmd": 5})):
        assert r.status_code == 400 and r.get_json()["error"]
    assert client.get("/api/processes?limit=1").status_code == 200
    assert client.post("/api/stability", data="{broken", content_type="application/json").status_code == 200
