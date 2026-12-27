"""The NVIDIA GPU in the readings: skipped while it sleeps (asking it would wake it), read through `nvidia-smi` otherwise."""
import os

from faketree import ROOT, fake_tool, tool_calls, w

PCI = "sys/bus/pci/devices/0000:01:00.0"
CSV = "NVIDIA GeForce RTX 4060 Laptop GPU, 48, 12.50, 210, 810, 7, 512, 8188, P8, 570.144"


def _nvidia(state="active"):
    w(f"{PCI}/vendor", "0x10de")
    w(f"{PCI}/class", "0x030200")
    w(f"{PCI}/power/runtime_status", state)


def _gpu(client):
    return client.get("/api/sensors").get_json()["gpu"]


def test_no_nvidia_card(client):
    assert _gpu(client) == {"present": False, "state": None}


def test_readings_come_from_nvidia_smi(client):
    _nvidia()
    fake_tool("nvidia-smi", CSV)
    g = _gpu(client)
    assert g == {"present": True, "state": "active", "name": "NVIDIA GeForce RTX 4060 Laptop GPU", "temp": 48.0, "watts": 12.5,
                 "mhz": 210.0, "mem_mhz": 810.0, "usage": 7.0, "vram_used": 512.0, "vram_total": 8188.0, "pstate": "P8",
                 "driver": "570.144"}
    call = tool_calls("nvidia-smi")[0]
    assert "--query-gpu=name,temperature.gpu,power.draw,clocks.gr,clocks.mem,utilization.gpu,memory.used,memory.total,pstate,driver_version" in call
    assert "--format=csv,noheader,nounits" in call


def test_a_sleeping_card_is_not_asked(client):
    _nvidia("suspended")
    fake_tool("nvidia-smi", CSV)
    assert _gpu(client) == {"present": True, "state": "suspended"}
    assert tool_calls("nvidia-smi") == []


def test_no_nvidia_smi_program(client):
    _nvidia()
    assert _gpu(client) == {"present": True, "state": "active"}


def test_a_failing_nvidia_smi_leaves_the_readings_out(client):
    _nvidia()
    fake_tool("nvidia-smi", "", code=9)
    assert _gpu(client) == {"present": True, "state": "active"}


def test_a_reading_that_is_not_a_number_is_null(client):
    _nvidia()
    fake_tool("nvidia-smi", CSV.replace("12.50", "[N/A]"))
    g = _gpu(client)
    assert g["watts"] is None and g["temp"] == 48.0
