"""Tests for Desktop GPU switching (NVIDIA dGPU vs AMD/Intel iGPU)."""
from __future__ import annotations

import os

from conftest import ROOT, w
from coolpilot.desktop import gpu_mode


def _setup_hybrid_sysfs(monkeypatch, tmp_path, *, display_owner="dgpu", hypr_env=None):
    # Create DRM nodes for both dGPU (0000:01:00.0 -> card1) and AMD iGPU (0000:05:00.0 -> card0)
    os.makedirs(os.path.join(ROOT, "sys/devices/pci0000:00/0000:00:01.1/0000:01:00.0/drm/card1"), exist_ok=True)
    igpu_dir = "sys/devices/pci0000:00/0000:05:00.0"
    w(f"{igpu_dir}/vendor", "0x1002")
    w(f"{igpu_dir}/class", "0x030000")
    os.makedirs(os.path.join(ROOT, igpu_dir, "drm/card0"), exist_ok=True)
    link = os.path.join(ROOT, "sys/bus/pci/devices/0000:05:00.0")
    if not os.path.islink(link):
        os.symlink(os.path.join(ROOT, igpu_dir), link)

    w("sys/class/drm/card0-eDP-2/status", "connected" if display_owner == "igpu" else "disconnected")
    w("sys/class/drm/card1-eDP-1/status", "connected" if display_owner == "dgpu" else "disconnected")

    home = tmp_path / "home"
    home.mkdir()
    hypr_dir = home / ".config" / "hypr"
    hypr_dir.mkdir(parents=True)
    (hypr_dir / "hyprland.lua").write_text('require("default.hypr.omarchy")\n-- user line\n')

    rundir = tmp_path / "run"
    (rundir / "hypr" / "sig1").mkdir(parents=True)

    uid = os.geteuid()
    gid = os.getegid()
    monkeypatch.setattr(gpu_mode, "_target_user", lambda: (uid, gid, str(home), str(rundir)))
    if hypr_env is not None:
        monkeypatch.setattr(gpu_mode, "_hyprland_env", lambda _u: dict(hypr_env))
    else:
        monkeypatch.setattr(gpu_mode, "_hyprland_env", lambda _u: None)
    return home, rundir


def test_unavailable_without_igpu(client, monkeypatch, tmp_path):
    # Remove any leftover iGPU symlink from another test
    link = os.path.join(ROOT, "sys/bus/pci/devices/0000:05:00.0")
    if os.path.islink(link):
        os.unlink(link)
    monkeypatch.setattr(gpu_mode, "_target_user", lambda: (1000, 1000, str(tmp_path), None))
    r = client.get("/api/gpu/desktop-mode")
    assert r.status_code == 200
    d = r.get_json()
    assert d["available"] is False
    assert d["configured"] == "dgpu"
    r2 = client.post("/api/gpu/desktop-mode", json={"mode": "igpu"})
    assert r2.status_code == 400


def test_switch_igpu_and_back_to_dgpu(client, monkeypatch, tmp_path):
    home, _ = _setup_hybrid_sysfs(
        monkeypatch, tmp_path,
        display_owner="dgpu",
        hypr_env={"LIBVA_DRIVER_NAME": "nvidia", "__GLX_VENDOR_LIBRARY_NAME": "nvidia"},
    )
    st = client.get("/api/gpu/desktop-mode").get_json()
    assert st["available"] is True
    assert st["configured"] == "dgpu"
    assert st["active"] == "dgpu"
    assert st["restart_required"] is False
    assert st["display_owner"] == "dgpu"
    assert st["igpu"]["pci"] == "0000:05:00.0"
    assert st["dgpu"]["pci"] == "0000:01:00.0"

    # Switch to iGPU
    r = client.post("/api/gpu/desktop-mode", json={"mode": "igpu"})
    assert r.status_code == 200
    st2 = r.get_json()
    assert st2["configured"] == "igpu"
    assert st2["active"] == "dgpu"
    assert st2["restart_required"] is True

    env_file = home / ".config" / "uwsm" / "env-hyprland.d" / "90-coolpilot-gpu"
    assert env_file.exists()
    env_txt = env_file.read_text()
    assert 'readlink -f "/dev/dri/by-path/pci-0000:05:00.0-card"' in env_txt
    assert 'readlink -f "/dev/dri/by-path/pci-0000:01:00.0-card"' in env_txt
    assert 'export AQ_DRM_DEVICES="${_cp_igpu}:${_cp_dgpu}"' in env_txt
    assert "export LIBVA_DRIVER_NAME=radeonsi" in env_txt
    assert "unset __GLX_VENDOR_LIBRARY_NAME" in env_txt

    lua_txt = (home / ".config" / "hypr" / "hyprland.lua").read_text()
    assert "-- user line" in lua_txt
    assert gpu_mode.BEGIN in lua_txt
    assert 'hl.env("LIBVA_DRIVER_NAME", "radeonsi")' in lua_txt
    assert 'hl.env("__GLX_VENDOR_LIBRARY_NAME", "mesa")' in lua_txt

    # Simulate Hyprland restarted with the resolved card0:card1 env: restart_required becomes False
    monkeypatch.setattr(
        gpu_mode, "_hyprland_env",
        lambda _u: {"AQ_DRM_DEVICES": "/dev/dri/card0:/dev/dri/card1"},
    )
    st3 = client.get("/api/gpu/desktop-mode").get_json()
    assert st3["active"] == "igpu"
    assert st3["configured"] == "igpu"
    assert st3["restart_required"] is False

    # Switch back to dGPU: env file removed and managed block stripped from hyprland.lua
    r_back = client.post("/api/gpu/desktop-mode", json={"mode": "dgpu"})
    assert r_back.status_code == 200
    st4 = r_back.get_json()
    assert st4["configured"] == "dgpu"
    assert st4["active"] == "igpu"
    assert st4["restart_required"] is True
    assert not env_file.exists()
    lua_after = (home / ".config" / "hypr" / "hyprland.lua").read_text()
    assert "-- user line" in lua_after
    assert gpu_mode.BEGIN not in lua_after


def test_rejects_invalid_mode(client, monkeypatch, tmp_path):
    _setup_hybrid_sysfs(monkeypatch, tmp_path)
    r = client.post("/api/gpu/desktop-mode", json={"mode": "turbo"})
    assert r.status_code == 400


def test_restart_session_calls_uwsm(client, monkeypatch, tmp_path):
    _setup_hybrid_sysfs(monkeypatch, tmp_path)
    calls = []
    monkeypatch.setattr(gpu_mode.shutil, "which", lambda name: "/usr/bin/uwsm" if name == "uwsm" else None)
    monkeypatch.setattr(gpu_mode.session, "run_as_user", lambda uid, rd, cmd, **kw: calls.append((uid, rd, cmd, kw)))
    r = client.post("/api/gpu/desktop-mode/restart", json={})
    assert r.status_code == 200
    assert r.get_json() == {"restarting": True, "method": "uwsm"}
    assert len(calls) == 1
    assert calls[0][2] == ["uwsm", "stop"]
    assert calls[0][3].get("wait") is False
