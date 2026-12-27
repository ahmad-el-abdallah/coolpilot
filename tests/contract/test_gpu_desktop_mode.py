"""Which GPU draws the desktop: the NVIDIA one, or the integrated one (so the NVIDIA GPU's memory stays free). Two files in the user's home, read at the next login."""
import os
import time

import pytest

import faketree
from faketree import ROOT, add_session, fake_process, fake_script, tool_calls, w

HOME = faketree.SESSION_HOME
ENV_FILE = os.path.join(HOME, ".config", "uwsm", "env-hyprland.d", "90-coolpilot-gpu")
LUA = os.path.join(HOME, ".config", "hypr", "hyprland.lua")
BEGIN = "-- BEGIN COOLPILOT DESKTOP GPU (managed by CoolPilot - edits only this block) --"
END = "-- END COOLPILOT DESKTOP GPU --"
ORIGINAL = 'require("default.hypr.omarchy")\n-- user line\n'


def hybrid(vendor="0x1002", owner="dgpu", lua=True):
    """An integrated GPU (0000:05:00.0, card0) next to the NVIDIA one (0000:01:00.0, card1), a logged-in Hyprland, and the laptop panel on `owner`."""
    add_session()
    d = "sys/devices/pci0000:00/0000:05:00.0"
    w(f"{d}/vendor", vendor)
    w(f"{d}/class", "0x030000")
    os.makedirs(os.path.join(ROOT, d, "drm", "card0"))
    os.makedirs(os.path.join(ROOT, "sys/devices/pci0000:00/0000:00:01.1/0000:01:00.0/drm/card1"))
    link = os.path.join(ROOT, "sys/bus/pci/devices/0000:05:00.0")
    os.symlink(os.path.join(ROOT, d), link)
    w("sys/class/drm/card0-eDP-2/status", "connected" if owner == "igpu" else "disconnected")
    w("sys/class/drm/card1-eDP-1/status", "connected" if owner == "dgpu" else "disconnected")
    if lua:
        os.makedirs(os.path.dirname(LUA))
        with open(LUA, "w") as f:
            f.write(ORIGINAL)


def read(path):
    with open(path) as f:
        return f.read()


def state(client):
    return client.get("/api/gpu/desktop-mode").get_json()


def test_unavailable_without_a_second_gpu(client):
    add_session()
    d = state(client)
    assert d["available"] is False and d["configured"] == "dgpu" and d["active"] is None and d["restart_required"] is False
    assert d["igpu"] is None and d["env_file"] is None and d["display_owner"] is None
    assert d["dgpu"] == {"vendor": "nvidia", "name": "NVIDIA dGPU", "pci": "0000:01:00.0", "card": None}
    r = client.post("/api/gpu/desktop-mode", json={"mode": "igpu"})
    assert r.status_code == 400 and r.get_json()["error"] == "desktop GPU switching needs both an integrated GPU and an NVIDIA GPU"


def test_describe(client):
    hybrid()
    d = state(client)
    assert d["available"] is True and d["configured"] == "dgpu" and d["active"] is None and d["restart_required"] is False
    assert d["igpu"] == {"vendor": "amd", "name": "AMD Radeon iGPU", "pci": "0000:05:00.0", "card": "card0", "vaapi": "radeonsi"}
    assert d["dgpu"] == {"vendor": "nvidia", "name": "NVIDIA dGPU", "pci": "0000:01:00.0", "card": "card1"}
    assert d["display_owner"] == "dgpu" and d["env_file"] == ENV_FILE


def test_an_intel_gpu_and_the_panel_on_it(client):
    hybrid(vendor="0x8086", owner="igpu")
    d = state(client)
    assert d["igpu"]["vendor"] == "intel" and d["igpu"]["vaapi"] == "iHD" and d["display_owner"] == "igpu"


@pytest.mark.parametrize("env, owner, expected", [
    ({"AQ_DRM_DEVICES": "/dev/dri/card0:/dev/dri/card1"}, "dgpu", "igpu"),
    ({"AQ_DRM_DEVICES": "/dev/dri/card1:/dev/dri/card0"}, "igpu", "dgpu"),
    ({"AQ_DRM_DEVICES": "/dev/dri/card7"}, "igpu", "igpu"),                      # not one of ours: where the panel is
    ({"__GLX_VENDOR_LIBRARY_NAME": "nvidia"}, "igpu", "dgpu"),
    ({"LIBVA_DRIVER_NAME": "nvidia"}, "igpu", "dgpu"),
    ({"HOME": "/home/x"}, "igpu", "igpu"),
    ({"HOME": "/home/x"}, None, "dgpu"),                                           # nothing says: the usual one
])
def test_which_gpu_the_running_desktop_uses(client, env, owner, expected):
    hybrid(owner=owner or "none")
    fake_process("Hyprland", env)
    assert state(client)["active"] == expected


def test_a_program_that_is_not_hyprland_does_not_say(client):
    hybrid()
    fake_process("firefox", {"AQ_DRM_DEVICES": "/dev/dri/card0"})
    assert state(client)["active"] is None


def test_switching_to_the_integrated_gpu_and_back(client):
    hybrid()
    fake_process("Hyprland", {"__GLX_VENDOR_LIBRARY_NAME": "nvidia"})
    d = client.post("/api/gpu/desktop-mode", json={"mode": "igpu"}).get_json()
    assert (d["configured"], d["active"], d["restart_required"]) == ("igpu", "dgpu", True)
    assert read(ENV_FILE) == (
        "# Managed by CoolPilot (Desktop GPU mode: igpu)\n"
        '_cp_igpu=$(readlink -f "/dev/dri/by-path/pci-0000:05:00.0-card" 2>/dev/null || true)\n'
        '_cp_dgpu=$(readlink -f "/dev/dri/by-path/pci-0000:01:00.0-card" 2>/dev/null || true)\n'
        'if [ -n "$_cp_igpu" ] && [ -n "$_cp_dgpu" ]; then\n'
        '  export AQ_DRM_DEVICES="${_cp_igpu}:${_cp_dgpu}"\n'
        'elif [ -n "$_cp_igpu" ]; then\n'
        '  export AQ_DRM_DEVICES="${_cp_igpu}"\n'
        'fi\n'
        "unset _cp_igpu _cp_dgpu\n"
        "export LIBVA_DRIVER_NAME=radeonsi\n"
        "unset __GLX_VENDOR_LIBRARY_NAME\n")
    assert read(LUA) == ORIGINAL + "\n" + BEGIN + "\n" + (
        "-- Override Omarchy nvidia.lua when rendering the desktop on the iGPU.\n"
        'hl.env("LIBVA_DRIVER_NAME", "radeonsi")\n'
        'hl.env("__GLX_VENDOR_LIBRARY_NAME", "mesa")\n') + END + "\n"
    backups = [f for f in os.listdir(os.path.dirname(LUA)) if f.startswith("hyprland.lua.bak.")]
    assert len(backups) == 1 and read(os.path.join(os.path.dirname(LUA), backups[0])) == ORIGINAL
    d = client.post("/api/gpu/desktop-mode", json={"mode": "igpu"}).get_json()   # again: nothing new to write
    assert d["configured"] == "igpu" and read(LUA).count(BEGIN) == 1
    assert len([f for f in os.listdir(os.path.dirname(LUA)) if f.startswith("hyprland.lua.bak.")]) == 1
    fake_process("Hyprland", {"AQ_DRM_DEVICES": "/dev/dri/card0:/dev/dri/card1"}, pid=4243)   # the desktop was restarted with it
    os.remove(os.path.join(ROOT, "proc", "4242", "comm"))
    d = state(client)
    assert (d["active"], d["restart_required"]) == ("igpu", False)
    d = client.post("/api/gpu/desktop-mode", json={"mode": "dgpu"}).get_json()
    assert (d["configured"], d["active"], d["restart_required"]) == ("dgpu", "igpu", True)
    assert not os.path.exists(ENV_FILE) and read(LUA) == ORIGINAL


def test_without_hyprland_lua_only_the_env_file_is_written(client):
    hybrid(lua=False)
    assert client.post("/api/gpu/desktop-mode", json={"mode": "igpu"}).status_code == 200
    assert os.path.exists(ENV_FILE) and not os.path.exists(LUA)


def test_a_lua_file_that_does_not_end_with_a_line_end(client):
    hybrid()
    with open(LUA, "w") as f:
        f.write("-- no end")
    client.post("/api/gpu/desktop-mode", json={"mode": "igpu"})
    assert read(LUA).startswith("-- no end\n\n" + BEGIN + "\n")
    client.post("/api/gpu/desktop-mode", json={"mode": "dgpu"})
    assert read(LUA) == "-- no end\n"


def test_the_mode_has_to_be_one_of_two(client):
    hybrid()
    for body in ({"mode": "turbo"}, {}, {"mode": " igpu x"}):
        r = client.post("/api/gpu/desktop-mode", json=body)
        assert r.status_code == 400
    assert client.post("/api/gpu/desktop-mode", json={"mode": "  igpu "}).status_code == 200   # spaces around it are fine
    assert client.post("/api/gpu/desktop-mode", json={"mode": "turbo"}).get_json()["error"] == "invalid desktop GPU mode 'turbo' (expected 'dgpu' or 'igpu')"


def test_a_saved_file_that_names_the_other_mode(client):
    hybrid()
    os.makedirs(os.path.dirname(ENV_FILE))
    with open(ENV_FILE, "w") as f:
        f.write("export AQ_DRM_DEVICES=/dev/dri/card0\n")
    assert state(client)["configured"] == "igpu"   # also when somebody else wrote it
    with open(ENV_FILE, "w") as f:
        f.write("# nothing\n")
    assert state(client)["configured"] == "dgpu"


def started(name):
    deadline = time.time() + 5
    while time.time() < deadline and not tool_calls(name):
        time.sleep(0.05)
    return tool_calls(name)


def test_restarting_with_uwsm(client):
    hybrid()
    fake_script("uwsm", "exit 0")
    assert client.post("/api/gpu/desktop-mode/restart", json={}).get_json() == {"restarting": True, "method": "uwsm"}
    assert started("uwsm") == ["stop"]


def test_restarting_with_hyprctl(client):
    hybrid()
    fake_script("hyprctl", "exit 0")
    assert client.post("/api/gpu/desktop-mode/restart", json={}).get_json() == {"restarting": True, "method": "hyprctl"}
    assert started("hyprctl") == ["dispatch exit"]


def test_nothing_to_restart_with(client):
    hybrid()
    r = client.post("/api/gpu/desktop-mode/restart", json={})
    assert r.status_code == 400 and r.get_json()["error"] == "neither uwsm nor hyprctl was found to restart the session"


def test_the_system_page_knows_the_switch_is_there(client):
    hybrid()
    assert client.get("/api/system").get_json()["features"]["gpu_mode_switch"] is True
