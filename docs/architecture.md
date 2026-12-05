# Architecture

## Overview

CoolPilot is a local web control panel for Linux laptops with a Flask backend and React frontend.

## Layers

### Backend (Flask + Waitress)
- Runs as **root** for sysfs write access
- Serves prebuilt React UI from `frontend/dist/`
- Single-threaded Waitress server on 127.0.0.1:8787
- Token-based authentication on all `/api` endpoints

### Frontend (React 19 + TypeScript + Vite)
- No CSS framework — single `styles.css`
- No router library — manual hash-based page switching in `App.tsx`
- No state management library — plain React hooks + direct API calls
- Prebuilt `dist/` committed to repo (install needs no Node)

### Init Systems (Dual Support)
- **systemd**: 4 units + 1 udev rule
- **OpenRC**: 4 init scripts + 1 udev rule + elogind sleep hook
- Installer auto-detects and installs the right one

### Hardware Abstraction
```
hw/
├── sysfs.py          # Whitelisted sysfs settings (security boundary)
├── sensors.py        # Temperature/frequency/usage readers
├── fans.py           # ASUS custom fan curves (hwmon)
├── gpu.py            # NVIDIA power state / snapshot
├── keyboard_rgb.py   # Write-only RGB (sysfs)
├── monitors.py       # Hyprland monitor arrangement (Lua config)
├── workspaces.py     # Hyprland workspace switch/move
├── nightlight.py     # hyprsunset daemon + config
├── pointer.py        # Touchpad/mouse speed (Hyprland/Sway/GNOME/KDE/X11)
└── processes.py      # Process memory info + cache management
```

---

## Key Design Patterns

### 1. Whitelisted Sysfs Writes (Security Boundary)
Only explicitly defined settings in `hw/sysfs.py::SETTINGS` can be written. Each write validates against live firmware min/max.

### 2. Firmware Reload on Mode Change
When `platform_profile` changes, ASUS firmware reloads its own fan curves and power limits. The `coolpilot-resume` service fires on every `SUBSYSTEM=="platform-profile"` udev event to re-apply. Kernel only emits when value actually changes → no loop.

### 3. Fan Mode Persistence
Three modes: `default` (factory), `stability` (anti-freeze curve), `custom` (user curves). Stored in `config.json`, re-applied at boot, resume, and platform-profile change.

### 4. Keyboard RGB is Write-Only
`kbd_rgb_mode` sysfs node is 0600 (-w-------), can't be read back. CoolPilot remembers last value set and replays at boot/resume via `enforce()`.

### 5. Desktop Session Access from Root
Backend runs as root but needs user's D-Bus/compositor socket:
```python
# desktop.py → run_as_user(uid, rundir, cmd, env={XDG_RUNTIME_DIR, DBUS_SESSION_BUS_ADDRESS})
```
Used by: `alerts.py`, `pointer.py`, `monitors.py`, `workspaces.py`, `nightlight.py`

### 6. Crash Detection Without journald (OpenRC)
`blackbox.py` records `shutdowns` table via SIGTERM handler (every init system sends SIGTERM on real shutdown). Boot with no clean-shutdown marker = crash. `diag.crash_history()` falls back to this when no `journalctl`.