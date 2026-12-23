"""The `coolpilot` command."""
from conftest import BATTERY, read


def test_cli_bar_json_formatting():
    from coolpilot import cli
    s = {"device": "X", "profile": "quiet", "stability": True, "cpu_temp": 51.6, "cpu_mhz": 1500,
         "gpu_state": "suspended", "fans": [3000, 2900], "fan_mode": "stability", "battery": 80,
         "ac": False, "charge_limit": 80, "full_once": False, "new_crash": True}
    out = cli.bar_json(s)
    assert out["text"] == "⚠ 󰈐 52°" and out["class"] == ["active", "crash"]
    assert "Stability mode: ON" in out["tooltip"] and "GPU asleep" in out["tooltip"]
    assert cli.bar_json(None, "down")["class"] == "error"


def test_cli_end_to_end_against_a_live_server(monkeypatch, capsys):
    import os
    import threading
    from werkzeug.serving import make_server
    from coolpilot import cli
    from coolpilot.app import create_app
    dist = os.environ["COOLPILOT_DIST"]
    os.makedirs(dist, exist_ok=True)
    with open(f"{dist}/index.html", "w") as f:
        f.write("<html><head></head><body></body></html>")
    srv = make_server("127.0.0.1", 0, None)
    port = srv.server_port
    srv.server_close()
    monkeypatch.setenv("COOLPILOT_EXTRA_HOSTS", f"127.0.0.1:{port}")
    srv = make_server("127.0.0.1", port, create_app("test-token"), threaded=True)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    monkeypatch.setattr(cli, "BASE", f"http://127.0.0.1:{port}")
    try:
        assert cli.cmd(["stability", "on"]) == 0
        assert read("sys/firmware/acpi/platform_profile") == "quiet"
        assert cli.cmd(["mode", "next"]) == 0                        # quiet -> balanced
        assert read("sys/firmware/acpi/platform_profile") == "balanced"
        assert cli.cmd(["charge", "full"]) == 0
        assert read(f"{BATTERY}/charge_control_end_threshold") == "100"
        assert cli.cmd(["fans", "stability"]) == 0
        assert read("sys/class/hwmon/hwmon9/pwm1_enable") == "1"
        assert cli.cmd(["fans", "performance"]) == 0
        assert cli.cmd(["gaming"]) == 0
        assert read("sys/firmware/acpi/platform_profile") == "performance"
        assert cli.cmd(["stability", "on"]) == 0
        capsys.readouterr()
        assert cli.cmd(["bar"]) == 0
        assert '"class": ["active"]' in capsys.readouterr().out
        assert cli.cmd(["status"]) == 0 and "Stability mode: ON" in capsys.readouterr().out
        try:
            cli.cmd(["profile", "Nope"])
            raise AssertionError("expected an error")
        except cli.CliError as e:
            assert "no profile called" in str(e)
    finally:
        srv.shutdown()
    monkeypatch.setattr(cli, "BASE", "http://127.0.0.1:1")                # nothing listening
    capsys.readouterr()
    assert cli.cmd(["bar"]) == 0 and '"class": "error"' in capsys.readouterr().out


def test_cli_export_and_import(client, monkeypatch, tmp_path, capsys):
    from coolpilot import cli
    calls = []

    def fake_api(method, path, body=None):
        calls.append((method, path, body))
        if path == "/backup":
            return client.get("/api/backup").get_json()
        return client.open(f"/api{path}", method=method, json=body).get_json()
    monkeypatch.setattr(cli, "api", fake_api)
    out = tmp_path / "b.json"
    assert cli.cmd(["export", str(out)]) == 0 and out.exists()
    assert cli.cmd(["import", str(out)]) == 0
    assert calls[-1][:2] == ("POST", "/backup/restore")
    assert "Settings restored" in capsys.readouterr().out
    assert cli.cmd(["alerts", "off"]) == 0 and client.get("/api/alerts").get_json()["enabled"] is False


def test_coolpilot_alone_opens_the_window(monkeypatch):
    from coolpilot import cli
    opened = []
    monkeypatch.setenv("DISPLAY", ":0")
    monkeypatch.delenv("SUDO_USER", raising=False)
    monkeypatch.setattr(cli, "_open_window", lambda url: opened.append(("window", url)) or True)
    monkeypatch.setattr(cli, "_open_in_browser", lambda url: opened.append(("browser", url)))
    url = f"{cli.BASE}/"
    assert cli.cmd([]) == 0 and cli.cmd(["open"]) == 0 and cli.cmd(["open", "--browser"]) == 0
    assert opened == [("window", url), ("window", url), ("browser", url)]
    monkeypatch.setattr(cli, "_open_window", lambda url: False)            # no WebKitGTK
    assert cli.cmd([]) == 0 and opened[-1] == ("browser", url)


def test_opening_without_a_desktop_says_where_the_page_is(monkeypatch):
    import pytest
    from coolpilot import cli
    monkeypatch.delenv("DISPLAY", raising=False)
    monkeypatch.delenv("WAYLAND_DISPLAY", raising=False)
    with pytest.raises(cli.CliError, match=cli.BASE):
        cli.cmd([])


def test_window_counts_as_open_only_when_it_says_so(monkeypatch, tmp_path):
    from coolpilot import cli
    fake = tmp_path / "python3"
    monkeypatch.setattr(cli, "_system_pythons", lambda: [str(fake)])
    monkeypatch.setattr(cli, "_focus_window", lambda: None)
    for script, shown in (("echo ready; exec sleep 0.2", True),            # a new window
                          ("exit 0", True),                                # one was open: focused
                          ("exit 1", False)):                              # no WebKitGTK, or no display
        fake.write_text(f"#!/bin/sh\n{script}\n")
        fake.chmod(0o755)
        assert cli._open_window("http://127.0.0.1:8787/") is shown


def test_window_keeps_only_its_own_pages():
    from coolpilot.app_window import is_internal
    base = "http://127.0.0.1:8787/"
    assert is_internal(base + "#/fans", base) and is_internal("blob:http://127.0.0.1:8787/x", base)
    for other in ("https://www.asus.com/", "http://127.0.0.1:9999/", "http://127.0.0.1:8787.evil.com/", "file:///etc/passwd"):
        assert not is_internal(other, base)
