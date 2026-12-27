"""Keyboard backlight."""
import os
import shutil

from faketree import ROOT, read, write_config


def test_keyboard_rgb_roundtrip(client):
    r = client.post("/api/keyboard", json={"mode": "breathing", "rgb": [10, 20, 30], "speed": 1})
    assert r.status_code == 200
    body = r.get_json()
    assert body == {"available": True, "mode": "breathing", "rgb": [10, 20, 30], "speed": 1}
    led = "sys/class/leds/asus::kbd_backlight/kbd_rgb_mode"
    assert read(led) == "1 1 10 20 30 1"
    assert client.get("/api/keyboard").get_json() == body


def test_keyboard_rgb_reapplies_at_boot(client, apply_boot):
    client.post("/api/keyboard", json={"mode": "breathing", "rgb": [10, 20, 30], "speed": 1})
    led = "sys/class/leds/asus::kbd_backlight/kbd_rgb_mode"
    open(os.path.join(ROOT, led), "w").write("")             # the hardware can't be read back: the program must replay it
    assert apply_boot().returncode == 0
    assert read(led) == "1 1 10 20 30 1"


def test_keyboard_rgb_validation(client):
    assert client.post("/api/keyboard", json={"mode": "nope", "rgb": [0, 0, 0], "speed": 0}).status_code == 400
    assert client.post("/api/keyboard", json={"mode": "static", "rgb": [999, 0, 0], "speed": 0}).status_code == 400
    assert client.post("/api/keyboard", json={"mode": "static", "rgb": [0, 0, 0], "speed": 9}).status_code == 400


def test_kbd_backlight_works_on_non_asus_led_name(client):
    """The keyboard backlight follows the kernel's `<driver>::kbd_backlight` name, not only ASUS's."""
    asus_dir = os.path.join(ROOT, "sys/class/leds/asus::kbd_backlight")
    shutil.move(asus_dir, os.path.join(ROOT, "sys/class/leds/dell::kbd_backlight"))
    s = client.get("/api/settings").get_json()
    kbd = next(x for x in s if x["key"] == "kbd_backlight")
    assert kbd["available"] is True and kbd["max"] == 3
    assert client.post("/api/settings/kbd_backlight", json={"value": 2}).status_code == 200
    assert read("sys/class/leds/dell::kbd_backlight/brightness") == "2"


def test_keyboard_rgb_not_available(client):
    os.remove(os.path.join(ROOT, "sys/class/leds/asus::kbd_backlight/kbd_rgb_mode"))   # not every laptop has the colour file
    assert client.get("/api/keyboard").get_json()["available"] is False
    assert client.post("/api/keyboard", json={"mode": "static", "rgb": [0, 0, 0], "speed": 0}).status_code == 400
