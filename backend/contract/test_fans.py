"""Fan curves and the fan mode buttons."""
from faketree import FAN_HWMON, read, w


def test_fan_curve_roundtrip(client):
    pts = [[40, 0], [50, 30], [60, 60], [65, 90], [70, 120], [80, 160], [85, 200], [90, 255]]
    r = client.post("/api/fans/1", json={"points": pts})
    assert r.status_code == 200
    fan1 = r.get_json()["fans"][0]
    assert fan1["custom"] is True and fan1["points"] == pts
    assert read("sys/class/hwmon/hwmon9/pwm1_enable") == "1"


def test_fan_curve_validation(client):
    bad_order = [[40, 0], [30, 30]] + [[60 + i, 100] for i in range(6)]
    assert client.post("/api/fans/1", json={"points": bad_order}).status_code == 400
    decreasing = [[40 + i * 5, 200 - i * 10] for i in range(8)]
    assert client.post("/api/fans/1", json={"points": decreasing}).status_code == 400
    assert client.post("/api/fans/1", json={"points": [[40, 0]]}).status_code == 400
    assert client.post("/api/fans/7", json={"custom": True}).status_code == 400


def _firmware_reloads_curves():
    """What the firmware does after a reboot / sleep / Silent-Balanced-Turbo change."""
    for fan in (1, 2):
        w(f"{FAN_HWMON}/pwm{fan}_enable", 2)


def test_fan_mode_stability_and_default(client):
    presets = client.get("/api/fans").get_json()["presets"]
    d = client.post("/api/fans/mode", json={"mode": "stability"}).get_json()
    assert d["mode"] == "stability" and d["controlled_by"] == "stability"
    assert read(f"{FAN_HWMON}/pwm1_enable") == "1" and read(f"{FAN_HWMON}/pwm2_enable") == "1"
    assert read(f"{FAN_HWMON}/pwm1_auto_point1_pwm") == str(presets["stability"][0][1])
    d = client.post("/api/fans/mode", json={"mode": "default"}).get_json()
    assert d["mode"] == "default" and read(f"{FAN_HWMON}/pwm1_enable") == "2"
    assert client.post("/api/fans/mode", json={"mode": "jet"}).status_code == 400


def test_fan_mode_survives_performance_mode_change(client):
    client.post("/api/fans/mode", json={"mode": "stability"})
    _firmware_reloads_curves()
    client.post("/api/settings/platform_profile", json={"value": "performance"})
    assert read(f"{FAN_HWMON}/pwm1_enable") == "1"


def test_fan_mode_reapplied_at_boot_without_boot_profile(client, apply_boot):
    client.post("/api/fans/mode", json={"mode": "stability"})
    _firmware_reloads_curves()
    apply_boot()
    assert read(f"{FAN_HWMON}/pwm1_enable") == "1"


def test_hand_edited_curve_becomes_custom_and_sticks(client):
    pts = [[40, 0], [50, 30], [60, 60], [65, 90], [70, 120], [80, 160], [85, 200], [90, 255]]
    d = client.post("/api/fans/1", json={"points": pts}).get_json()
    assert d["mode"] == "custom"
    _firmware_reloads_curves()
    client.post("/api/settings/platform_profile", json={"value": "quiet"})
    assert read(f"{FAN_HWMON}/pwm1_enable") == "1" and read(f"{FAN_HWMON}/pwm2_enable") == "2"
    assert read(f"{FAN_HWMON}/pwm1_auto_point2_pwm") == "30"


def test_stability_mode_fan_option_wins_then_hands_back(client):
    presets = client.get("/api/fans").get_json()["presets"]
    client.post("/api/fans/mode", json={"mode": "default"})
    client.post("/api/stability/config", json={"fans": {"enabled": True, "preset": "max"}})
    client.post("/api/stability", json={"enabled": True})
    assert client.get("/api/fans").get_json()["controlled_by"] == "stability_mode"
    assert read(f"{FAN_HWMON}/pwm1_auto_point1_pwm") == str(presets["max"][0][1])
    client.post("/api/stability", json={"enabled": False})
    assert read(f"{FAN_HWMON}/pwm1_enable") == "2"  # back to the Fans page choice (default)
