# Architecture

## Overview

CoolPilot is a local web control panel for Linux laptops with a Flask backend and React frontend.

## Layers

### Backend (Flask + Waitress)
- Runs as **root** for sysfs write access
- Serves prebuilt React UI from `frontend/dist/`
- Waitress server with 4 threads on 127.0.0.1:8787
- Token-based authentication on all `/api` endpoints
- `app.py` only puts the app together. The URLs live in `routes/`, one Flask blueprint per area; each route reads the
  request, calls a function in `hw/`, `desktop/`, `tuning/`, `monitoring/` or `docker_engine/`, and answers in JSON

### Frontend (React 19 + TypeScript + Vite)
- No CSS framework — single `styles.css`
- No router library — manual hash-based page switching in `app/App.tsx`; the pages are listed in `app/pages.tsx`
- No state management library — plain React hooks + direct API calls
- Prebuilt `dist/` committed to repo (install needs no Node)

### Window (GTK 3 + WebKitGTK)
- `app_window.py` shows the same UI in a native window; the page still works in any browser
- Runs as the **desktop user**, started by `coolpilot` / `coolpilot open` and the launcher entry
- Runs on the **system** Python (`/usr/bin/python3 -I`), because PyGObject comes from distro packages, not the venv. So it
  imports nothing from the rest of the app
- `cli.py` waits for it to print `ready`; if it exits with an error first, `cli.py` opens a browser instead
- Why WebKitGTK: it is a system package on every supported distro, while Electron and Qt WebEngine each bring Chromium, and
  a native UI would mean maintaining all 21 pages twice. GTK 3 rather than 4 because every supported distro has that build

### Init Systems (Dual Support)
- **systemd**: 3 units + 1 udev rules file
- **OpenRC**: 3 init scripts + 1 udev rules file + elogind sleep hook
- Installer auto-detects and installs the right one

### Backend folders

| Folder | What belongs there |
|---|---|
| `routes/` | `/api` URLs only: read the request, call one of the folders below, answer in JSON |
| `hw/` | The hardware, through sysfs, hwmon and `nvidia-smi`. `hw/sysfs.py` is the security boundary: the whitelist of settings |
| `desktop/` | Settings owned by the logged-in user's session: monitors, workspaces, pointer speed, night light, which GPU draws the desktop |
| `tuning/` | How the laptop is set up: profiles, Stability mode, fan mode, charge limit, backup, and the saved config (`config_store.py`) |
| `monitoring/` | What the laptop is doing and has done: black box, alerts, processes, crash tests, repair report |
| `docker_engine/` | Docker, through its Python SDK or else the `docker` command (`connection.py` decides) |

`omo_agent.py`, `vibe_app.py` and `wipe_files.py` are single-file features, so they sit next to `app.py`.
`docs/development.md` lists every file.

### Frontend folders

| Folder | What belongs there |
|---|---|
| `app/` | The shell around every page: page list, sidebar, search |
| `features/<area>/` | The pages of one area and everything only they use |
| `shared/` | What several features use: `api/` (client and types), `hooks.ts`, `format.ts`, `components/` |

---

## Key Design Patterns

### 1. Whitelisted Sysfs Writes (Security Boundary)
Only explicitly defined settings in `hw/sysfs.py::SETTINGS` can be written. Each write validates against live firmware min/max.

### 2. Firmware Reload on Mode Change
When `platform_profile` changes, ASUS firmware reloads its own fan curves and power limits. The `coolpilot-resume` service fires on every `SUBSYSTEM=="platform-profile"` udev event to re-apply. Kernel only emits when value actually changes → no loop.

### 3. Fan Mode Persistence
Four modes: `default` (factory), `stability` (anti-freeze curve), `performance` (faster curve for long heavy loads), `custom` (user curves). Stored in `config.json`, re-applied at boot, resume, and platform-profile change.

### 4. Keyboard RGB is Write-Only
`kbd_rgb_mode` sysfs node is 0600 (-w-------), can't be read back. CoolPilot remembers last value set and replays at boot/resume via `enforce()`.

### 5. Desktop Session Access from Root
Backend runs as root but needs user's D-Bus/compositor socket:
```python
# desktop/session.py → run_as_user(uid, rundir, cmd, env={XDG_RUNTIME_DIR, DBUS_SESSION_BUS_ADDRESS})
```
Used by: `monitoring/alerts.py`, `wipe_files.py`, and every module in `desktop/` (the Hyprland ones through `desktop/hyprland.py`)

### 6. Crash Detection Without journald (OpenRC)
`monitoring/blackbox.py` records `shutdowns` table via SIGTERM handler (every init system sends SIGTERM on real shutdown). Boot with no clean-shutdown marker = crash. `crash_diagnostics.crash_history()` falls back to this when no `journalctl`.

### 7. Changes to the Displays Undo Themselves
`desktop/monitors.py` holds the timer for "Keep these display settings?", not the page: the page may be on the screen that went
dark. A watcher thread in the service looks every 3 s at `/sys/class/drm/*/status` and the desktops' sockets (small files, no
programs started) and puts back the arrangement remembered for that set of monitors.

`desktop/display_layout.py` is pure arithmetic on plain dicts. Each module in `desktop/display_backends/` only has `read()`,
`apply()` and `TRAITS`, so a new desktop is one new file and one line in `find()`.
