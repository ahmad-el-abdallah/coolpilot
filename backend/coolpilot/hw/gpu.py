"""NVIDIA dGPU status and desktop GPU switcher (RTX dGPU vs AMD/Intel iGPU).

Status polling skips nvidia-smi while the GPU is runtime-suspended so polling
the dashboard doesn't wake it up and waste power.

Desktop GPU switching manages two user-scoped Hyprland/UWSM files so the user
can choose between:
  - "dgpu": default direct NVIDIA rendering (best for gaming / lowest latency)
  - "igpu": render Hyprland and desktop apps on the AMD/Intel iGPU so the
            NVIDIA dGPU's VRAM stays free for local AI / CUDA workloads.

Takes effect on the next Hyprland session start (AQ_DRM_DEVICES is read by
Hyprland's Aquamarine backend at startup).
"""
from __future__ import annotations

import glob
import os
import pwd
import re
import shutil
import subprocess
import time

from .. import desktop
from . import sysfs

FIELDS = ["name", "temperature.gpu", "power.draw", "clocks.gr", "clocks.mem",
          "utilization.gpu", "memory.used", "memory.total", "pstate", "driver_version"]

MODES = ("dgpu", "igpu")
UWSM_ENV_REL = os.path.join(".config", "uwsm", "env-hyprland.d", "90-coolpilot-gpu")
HYPR_LUA_REL = os.path.join(".config", "hypr", "hyprland.lua")
BEGIN = "-- BEGIN COOLPILOT DESKTOP GPU (managed by CoolPilot - edits only this block) --"
END = "-- END COOLPILOT DESKTOP GPU --"
BLOCK_RE = re.compile(r"\n?" + re.escape(BEGIN) + r".*?" + re.escape(END) + r"\n?", re.DOTALL)


class GpuModeError(ValueError):
    pass


def _pci_dev() -> str | None:
    for d in sorted(glob.glob(os.path.join(sysfs.ROOT, "sys/bus/pci/devices/*"))):
        try:
            with open(f"{d}/vendor") as v, open(f"{d}/class") as c:
                if v.read().strip() == "0x10de" and c.read().strip().startswith("0x03"):
                    return d
        except OSError:
            continue
    return None


def _gpu_devices() -> tuple[dict | None, dict | None]:
    """Return (igpu, dgpu) descriptors discovered from sysfs PCI devices."""
    igpu = None
    dgpu = None
    for d in sorted(glob.glob(os.path.join(sysfs.ROOT, "sys/bus/pci/devices/*"))):
        try:
            with open(f"{d}/vendor") as v, open(f"{d}/class") as c:
                vendor = v.read().strip().lower()
                cls = c.read().strip().lower()
        except OSError:
            continue
        if not cls.startswith("0x03"):
            continue
        pci = os.path.basename(d)
        cards = sorted(glob.glob(os.path.join(d, "drm", "card[0-9]*")))
        card = os.path.basename(cards[0]) if cards else None
        if vendor == "0x10de" and dgpu is None:
            dgpu = {"vendor": "nvidia", "name": "NVIDIA dGPU", "pci": pci, "card": card}
        elif vendor == "0x1002" and igpu is None:
            igpu = {"vendor": "amd", "name": "AMD Radeon iGPU", "pci": pci, "card": card, "vaapi": "radeonsi"}
        elif vendor == "0x8086" and igpu is None:
            igpu = {"vendor": "intel", "name": "Intel iGPU", "pci": pci, "card": card, "vaapi": "iHD"}
    return igpu, dgpu


def _display_owner(igpu: dict | None, dgpu: dict | None) -> str | None:
    """Return which GPU currently drives the built-in laptop panel (eDP), if known."""
    for st_path in sorted(glob.glob(os.path.join(sysfs.ROOT, "sys/class/drm/card*-eDP-*/status"))):
        try:
            with open(st_path) as f:
                if f.read().strip() != "connected":
                    continue
        except OSError:
            continue
        connector = os.path.basename(os.path.dirname(st_path))
        card = connector.split("-", 1)[0]
        if igpu and igpu.get("card") == card:
            return "igpu"
        if dgpu and dgpu.get("card") == card:
            return "dgpu"
    return None


def _target_user() -> tuple[int, int, str, str | None] | None:
    """Resolve (uid, gid, home, rundir) for the desktop user owning Hyprland."""
    sess = desktop.sessions()
    chosen: tuple[int, str | None] | None = None
    for uid, rundir in sess:
        if glob.glob(os.path.join(rundir, "hypr", "*")):
            chosen = (uid, rundir)
            break
    if chosen is None and sess:
        chosen = sess[0]
    if chosen is None and os.geteuid() != 0:
        chosen = (os.geteuid(), None)
    if chosen is None:
        return None
    uid, rundir = chosen
    try:
        pw = pwd.getpwuid(uid)
    except KeyError:
        return None
    return uid, pw.pw_gid, pw.pw_dir, rundir


def _hyprland_env(uid: int) -> dict[str, str] | None:
    """Read the environment of the user's running Hyprland compositor, if any."""
    proc_root = os.path.join(sysfs.ROOT, "proc")
    try:
        entries = os.listdir(proc_root)
    except OSError:
        return None
    for pid in entries:
        if not pid.isdigit():
            continue
        pdir = os.path.join(proc_root, pid)
        try:
            if os.stat(pdir).st_uid != uid:
                continue
            with open(os.path.join(pdir, "comm")) as f:
                if f.read().strip() != "Hyprland":
                    continue
            with open(os.path.join(pdir, "environ"), "rb") as f:
                raw = f.read()
        except OSError:
            continue
        env: dict[str, str] = {}
        for item in raw.split(b"\x00"):
            if b"=" in item:
                k, v = item.split(b"=", 1)
                env[k.decode("utf-8", "replace")] = v.decode("utf-8", "replace")
        return env
    return None


def _configured_mode(home: str) -> str:
    path = os.path.join(home, UWSM_ENV_REL)
    try:
        with open(path) as f:
            txt = f.read()
    except OSError:
        return "dgpu"
    if "Desktop GPU mode: igpu" in txt or "AQ_DRM_DEVICES=" in txt:
        return "igpu"
    return "dgpu"


def _active_mode(uid: int, igpu: dict | None, dgpu: dict | None, display_owner: str | None) -> str | None:
    env = _hyprland_env(uid)
    if env is None:
        return None
    drm = env.get("AQ_DRM_DEVICES", "")
    if drm:
        first = drm.split(":", 1)[0]
        if igpu and igpu.get("card") and first.endswith("/" + igpu["card"]):
            return "igpu"
        if dgpu and dgpu.get("card") and first.endswith("/" + dgpu["card"]):
            return "dgpu"
    if env.get("__GLX_VENDOR_LIBRARY_NAME") == "nvidia" or env.get("LIBVA_DRIVER_NAME") == "nvidia":
        return "dgpu"
    if display_owner in MODES:
        return display_owner
    return "dgpu"


def _chown_user(path: str, uid: int, gid: int) -> None:
    if os.geteuid() == 0:
        try:
            os.chown(path, uid, gid)
        except OSError:
            pass


def _makedirs_user(path: str, home: str, uid: int, gid: int) -> None:
    """Create directories inside home, chowning each newly created segment to uid:gid."""
    missing = []
    cur = path
    while cur and cur != home and cur != os.path.dirname(cur) and not os.path.exists(cur):
        missing.append(cur)
        cur = os.path.dirname(cur)
    os.makedirs(path, exist_ok=True)
    for d in reversed(missing):
        _chown_user(d, uid, gid)


def desktop_mode() -> dict:
    igpu, dgpu = _gpu_devices()
    display_owner = _display_owner(igpu, dgpu)
    user = _target_user()
    if not igpu or not dgpu or user is None:
        return {
            "available": False,
            "configured": "dgpu",
            "active": None,
            "restart_required": False,
            "display_owner": display_owner,
            "igpu": igpu,
            "dgpu": dgpu,
            "env_file": None,
        }
    uid, _gid, home, _rundir = user
    configured = _configured_mode(home)
    active = _active_mode(uid, igpu, dgpu, display_owner)
    return {
        "available": True,
        "configured": configured,
        "active": active,
        "restart_required": active is not None and active != configured,
        "display_owner": display_owner,
        "igpu": igpu,
        "dgpu": dgpu,
        "env_file": os.path.join(home, UWSM_ENV_REL),
    }


def _update_hypr_lua(home: str, uid: int, gid: int, mode: str, vaapi: str) -> None:
    lua_path = os.path.join(home, HYPR_LUA_REL)
    if not os.path.exists(lua_path):
        return
    try:
        with open(lua_path) as f:
            text = f.read()
    except OSError as e:
        raise GpuModeError(f"couldn't read hyprland.lua ({e.strerror or e})")

    if mode == "igpu":
        block = (
            f"{BEGIN}\n"
            f'-- Override Omarchy nvidia.lua when rendering the desktop on the iGPU.\n'
            f'hl.env("LIBVA_DRIVER_NAME", "{vaapi}")\n'
            f'hl.env("__GLX_VENDOR_LIBRARY_NAME", "mesa")\n'
            f"{END}\n"
        )
        if BLOCK_RE.search(text):
            new_text = BLOCK_RE.sub("\n" + block, text, count=1)
        else:
            sep = "" if not text else ("\n" if text.endswith("\n") else "\n\n")
            new_text = text + sep + block
    else:
        if not BLOCK_RE.search(text):
            return
        new_text = BLOCK_RE.sub("\n", text).rstrip("\n") + "\n"

    if new_text == text:
        return
    try:
        backup = f"{lua_path}.bak.{int(time.time())}"
        shutil.copy2(lua_path, backup)
        _chown_user(backup, uid, gid)
        with open(lua_path, "w") as f:
            f.write(new_text)
        _chown_user(lua_path, uid, gid)
    except OSError as e:
        raise GpuModeError(f"couldn't update hyprland.lua ({e.strerror or e})")


def set_desktop_mode(mode: str) -> dict:
    if mode not in MODES:
        raise GpuModeError(f"invalid desktop GPU mode '{mode}' (expected 'dgpu' or 'igpu')")
    igpu, dgpu = _gpu_devices()
    if not igpu or not dgpu:
        raise GpuModeError("desktop GPU switching needs both an integrated GPU and an NVIDIA GPU")
    user = _target_user()
    if user is None:
        raise GpuModeError("no logged-in desktop user found")
    uid, gid, home, _rundir = user

    env_path = os.path.join(home, UWSM_ENV_REL)
    vaapi = igpu.get("vaapi", "radeonsi")
    try:
        if mode == "igpu":
            _makedirs_user(os.path.dirname(env_path), home, uid, gid)
            igpu_by_path = f"/dev/dri/by-path/pci-{igpu['pci']}-card"
            dgpu_by_path = f"/dev/dri/by-path/pci-{dgpu['pci']}-card"
            content = (
                "# Managed by CoolPilot (Desktop GPU mode: igpu)\n"
                f'_cp_igpu=$(readlink -f "{igpu_by_path}" 2>/dev/null || true)\n'
                f'_cp_dgpu=$(readlink -f "{dgpu_by_path}" 2>/dev/null || true)\n'
                'if [ -n "$_cp_igpu" ] && [ -n "$_cp_dgpu" ]; then\n'
                '  export AQ_DRM_DEVICES="${_cp_igpu}:${_cp_dgpu}"\n'
                'elif [ -n "$_cp_igpu" ]; then\n'
                '  export AQ_DRM_DEVICES="${_cp_igpu}"\n'
                'fi\n'
                "unset _cp_igpu _cp_dgpu\n"
                f"export LIBVA_DRIVER_NAME={vaapi}\n"
                "unset __GLX_VENDOR_LIBRARY_NAME\n"
            )
            with open(env_path, "w") as f:
                f.write(content)
            _chown_user(env_path, uid, gid)
        else:
            if os.path.exists(env_path):
                os.remove(env_path)
    except OSError as e:
        raise GpuModeError(f"couldn't update {UWSM_ENV_REL} ({e.strerror or e})")

    _update_hypr_lua(home, uid, gid, mode, vaapi)
    return desktop_mode()


def restart_session() -> dict:
    """Ask UWSM (or Hyprland) to end the active session so login reloads the new GPU env."""
    user = _target_user()
    if user is None or not user[3]:
        raise GpuModeError("no active desktop session found to restart")
    uid, _gid, _home, rundir = user
    if shutil.which("uwsm"):
        desktop.run_as_user(uid, rundir, ["uwsm", "stop"], wait=False)
        return {"restarting": True, "method": "uwsm"}
    sigs = glob.glob(os.path.join(rundir, "hypr", "*"))
    if sigs and shutil.which("hyprctl"):
        desktop.run_as_user(uid, rundir, ["hyprctl", "dispatch", "exit"],
                            extra_env={"HYPRLAND_INSTANCE_SIGNATURE": os.path.basename(sigs[0])},
                            wait=False)
        return {"restarting": True, "method": "hyprctl"}
    raise GpuModeError("neither uwsm nor hyprctl was found to restart the session")


def power_state() -> str | None:
    d = _pci_dev()
    if not d:
        return None
    try:
        with open(f"{d}/power/runtime_status") as f:
            return f.read().strip()
    except OSError:
        return None


def snapshot() -> dict:
    state = power_state()
    out: dict = {"present": state is not None, "state": state}
    if state == "suspended" or not shutil.which("nvidia-smi"):
        return out
    try:
        r = subprocess.run(
            ["nvidia-smi", f"--query-gpu={','.join(FIELDS)}", "--format=csv,noheader,nounits"],
            capture_output=True, text=True, timeout=3)
        vals = [x.strip() for x in r.stdout.strip().split(",")]
        if r.returncode == 0 and len(vals) == len(FIELDS):
            def num(x):
                try:
                    return float(x)
                except ValueError:
                    return None
            out.update(name=vals[0], temp=num(vals[1]), watts=num(vals[2]), mhz=num(vals[3]),
                       mem_mhz=num(vals[4]), usage=num(vals[5]), vram_used=num(vals[6]),
                       vram_total=num(vals[7]), pstate=vals[8], driver=vals[9])
    except (OSError, subprocess.TimeoutExpired):
        out["error"] = "nvidia-smi failed"
    return out
