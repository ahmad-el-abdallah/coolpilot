"""When the settings folder can't be written (a full or read-only disk), a change says that it won't last instead of reporting success."""
import os

import pytest

from faketree import CONF, config, read, w

pytestmark = pytest.mark.skipif(os.geteuid() == 0, reason="root writes into read-only folders")


@pytest.fixture
def read_only_config():
    mode = os.stat(CONF).st_mode
    os.chmod(CONF, 0o555)
    yield
    os.chmod(CONF, mode)


def test_a_change_that_cannot_be_saved_is_an_error(client, read_only_config):
    before = config()
    r = client.post("/api/alerts", json={"enabled": False})
    assert r.status_code == 500
    assert r.get_json()["error"].startswith(f"this couldn't be saved, so it won't last - {CONF}/config.json: ")
    assert config() == before
    assert client.post("/api/profiles", json={"name": "Lectures"}).status_code == 500


def test_the_hardware_still_gets_the_setting(client, read_only_config):
    boost = "sys/devices/system/cpu/cpu0/cpufreq/boost"
    w(boost, "1")
    assert client.post("/api/settings/cpu_boost", json={"value": False}).status_code == 500
    assert read(boost) == "0"


def test_reading_goes_on_and_saving_works_again_later(client, read_only_config):
    client.post("/api/alerts", json={"enabled": False})
    assert client.get("/api/alerts").status_code == 200 and client.get("/api/status").status_code == 200
    os.chmod(CONF, 0o755)
    assert client.post("/api/alerts", json={"enabled": False}).status_code == 200
    assert config()["alerts"]["enabled"] is False
