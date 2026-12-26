"""Token, host check and the token injected into the page. These belong to the TCP service; the C++ one checks who is calling on its socket instead."""
import os

import pytest

from faketree import ROOT, read

pytestmark = pytest.mark.skipif(bool(os.environ.get("COOLPILOT_CONTRACT_SOCKET")), reason="TCP only")


def test_missing_token_rejected(client):
    r = client.get("/api/settings", headers={"X-CoolPilot-Token": ""})
    assert r.status_code == 403


def test_wrong_token_rejected(client):
    r = client.post("/api/settings/charge_limit", json={"value": 80}, headers={"X-CoolPilot-Token": "nope"})
    assert r.status_code == 403
    assert read("sys/class/power_supply/BAT1/charge_control_end_threshold") == "100"


def test_foreign_host_rejected(client):
    r = client.get("/api/settings", headers={"Host": "evil.example:8787"})
    assert r.status_code == 403


def test_token_injected_into_page(client):
    dist = os.path.join(ROOT, "dist")
    os.makedirs(dist, exist_ok=True)
    with open(f"{dist}/index.html", "w") as f:
        f.write("<html><head></head><body></body></html>")
    r = client.get("/", headers={"X-CoolPilot-Token": ""})
    assert r.status_code == 200
    assert b'name="coolpilot-token" content="contract-token"' in r.data
