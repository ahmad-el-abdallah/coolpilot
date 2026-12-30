# Architecture

## Overview

CoolPilot is a local control panel for Linux laptops, written in C++20 and Qt 6. It is **two programs that talk over a Unix
socket**, plus four small helpers. There is no web server, no browser page and no Python.

```
coolpilot-window   the window, as the user      Qt Quick (Controls Basic, Svg), Network, DBus
coolpilot-cli      `coolpilot status|mode|…`    Qt Core only; `coolpilot` with no argument opens the window
coolpilot-bar      `coolpilot bar` for bars     Qt Core only, plain AF_UNIX, no event loop (4–5 ms per run)
   │  /run/coolpilot/socket, one JSON line each way
   ▼
coolpilotd         the service, as root         Qt Core + Network. No GUI libraries
   │
   └─ sysfs · hwmon · nvidia-smi · the user's session (Hyprland, Sway, GNOME, KDE, X11) · the Docker Engine socket

coolpilot-wipe     wipes files, as the user (never root)
coolpilot-recover  finds deleted files on a drive, as the user (never root)   Qt Core + DBus, The Sleuth Kit, FUSE; PhotoRec, ddrescue
```

Everything is installed by `install.sh` into `/opt/coolpilot/libexec/` (one folder: the command finds the window beside itself, and
the window finds its two helpers there). `/usr/local/bin/coolpilot` is a small `sh` wrapper (`bar` goes to `coolpilot-bar`, the
rest to `coolpilot-cli`).

## Why two programs

The service has to write to the hardware as root, raise alerts and re-apply settings while no window is open. A window as
root is unsafe, and a window that never closes isn't light. So: a small root **service** without any interface, and a **window**
that runs as the user and is gone when closed. Set up Vibe, Omo Agent, Wipe & recover and Virtual machines act as the desktop user anyway, so the window
does them itself (`window/src/tools/`, library `usertools`); the service doesn't serve them.

## The socket protocol

One connection per request (a pull or a stop that takes a minute never holds up a poll). A request is one JSON line
`{"method", "path", "body"}` (`"text"` instead of `"body"` for a body that isn't JSON); the answer is `{"status", "body"}`. The paths
are the old API paths (`/api/sensors`, `/api/settings`, …) and are never renamed (Omo Agent stays `/api/omega-agent`). Who may
talk is decided by the peer's user id (`SO_PEERCRED`): root and the account CoolPilot was installed for (`COOLPILOT_USER`).

## Layers

### Service (`service/`, `coolpilotd`)
- Runs as **root** for sysfs write access; `RuntimeDirectory=coolpilot` (systemd) or `checkpath` (OpenRC) makes `/run/coolpilot`
- `main.cpp` reads the environment, opens the socket, handles SIGTERM, starts the charge-limit watcher, the alert
  watcher and the display watcher. `coolpilotd --apply [--reapply]` is what the boot and resume units run: it puts the saved choices
  back and exits without opening the socket (exit 1 = something was skipped, which is expected on battery)
- `server.*` is the socket and the caller check, `api.*` the calls; the work is in the other files (see `development.md`)
- Files on disk keep their format: `config.json`, `profiles.json`, `stability.json`

### Window (`window/`, `coolpilot-window`)
- Qt Quick, all 19 pages, `Ctrl+K` search, follows the Omarchy theme and language; runs as the **desktop user**
- `client.*` asks the service (and answers Vibe, Omo Agent, Wipe & recover and Virtual machines itself); `poller.*` asks one address again and again
  for a page, and only while the window can be seen
- `tools/helperprocess.*` starts the two helpers when they are first needed and speaks JSON lines with them. Closing their input ends them
- One window at a time (`instance.*`): a second start tells the first, which comes to the front
- The numbers of "Identify" (Displays page) are drawn by the window (`IdentifySigns.qml`)
- Rules: no private Qt API, no endless animation, sparklines are `Shape` paths and not `Canvas`, every timer is tied to the window
  being visible

### Init Systems (Dual Support)
- **systemd**: 3 units + 1 udev rules file
- **OpenRC**: 3 init scripts + 1 udev rules file + elogind sleep hook
- Installer auto-detects and installs the right one

## What it costs (measured on the FA507NVR, 2026-12-26; CPU in percent of one core)

| Part | Python + WebKitGTK | C++ and Qt |
|---|---|---|
| `coolpilot bar` every 5 s | 1.2% (62 ms CPU a run) | 0.08–0.10% (4–5 ms a run) |
| Window memory | 230 MB (PSS, 3 processes) | 86–95 MB after a tour of all 21 pages (70 MB with only the Dashboard) |
| Window CPU on the Dashboard | 2% | 0.3%, and 0 while hidden |
| Installed size | 27 MB plus WebKitGTK (137 MB) | a few MB plus Qt |

The service's own CPU and memory in C++ (the old numbers were 0.9% and 54 MB) have not been measured on the laptop: 58% of what the
service uses is time inside the kernel (reading sensors), which C++ doesn't make faster.

## Decisions

- **The browser version is gone** (decided 2026-12-26). No web server, no `http://127.0.0.1:8787`, no `coolpilot open --browser`.
- **The look is Vibe's**, following the Omarchy theme.
- **Only the account CoolPilot was installed for (and root) may control it.** This laptop has just one personal account.
- **The black box and the pages on it are gone** (decided 2026-12-27, the user's call): *History & black box*, *Repair report* and *Crash
  diagnostics*, with the recorder, crash detection, the crash-test script and SQLite. Alerts kept their own look at the laptop every 2 s
  (`alerts::startWatcher()`), and the bar's GPU temperature comes from `gpu::recentTemp()`. Old backups that hold their settings still import.
- **Hardware writes only through the whitelist**, checked against the firmware's live limits.
- **Phase 4 skipped the day-long comparison and the two weeks of daily use** (2026-12-27, the user's call). The C++ service had not
  run as root on the laptop before the switch. The way back: the git tag `python-last` is the last Python version, and
  `ci/downgrade-test.sh` shows that installing it over the new version keeps the settings and the token.

## Key Design Patterns

### 1. Whitelisted Sysfs Writes (Security Boundary)
Only explicitly defined settings in `service/src/hardware/settings.cpp` (written through `sysfs.cpp`) can be written. Each write validates against live firmware min/max.

### 2. Firmware Reload on Mode Change
When `platform_profile` changes, ASUS firmware reloads its own fan curves and power limits. The `coolpilot-resume` service fires on every `SUBSYSTEM=="platform-profile"` udev event to re-apply. Kernel only emits when value actually changes → no loop.

### 3. Fan Mode Persistence
Four modes: `default` (factory), `stability` (anti-freeze curve), `performance` (faster curve for long heavy loads), `custom` (user curves). Stored in `config.json`, re-applied at boot, resume, and platform-profile change.

### 4. Keyboard RGB is Write-Only
`kbd_rgb_mode` sysfs node is 0600 (-w-------), can't be read back. CoolPilot remembers last value set and replays at boot/resume via `enforce()`.

### 5. Desktop Session Access from Root
The service runs as root but needs the user's D-Bus/compositor socket: `service/src/desktop/session.cpp` starts the desktop's own programs (`hyprctl`, `swaymsg`, `gdbus`, `kscreen-doctor`, `xrandr`, `notify-send`…) as the logged-in user with that user's `XDG_RUNTIME_DIR` and `DBUS_SESSION_BUS_ADDRESS`. Used by alert delivery and everything in `monitors.cpp`, `pointer.cpp`, `nightlight.cpp` and the workspaces calls.

### 6. Changes to the Displays Undo Themselves
`service/src/displays/monitors.cpp` holds the timer for "Keep these display settings?", not the page: the page may be on the screen that went
dark. A timer in the service looks every 3 s at `/sys/class/drm/*/status` and the desktops' sockets (small files, no
programs started) and puts back the arrangement remembered for that set of monitors.

`displaylayout.cpp` is pure arithmetic on plain values (tested against `service/tests/golden/layout.json`). Each desktop backend (`hyprlanddisplays.cpp`, `swaydisplays.cpp`, `kdedisplays.cpp`, `x11displays.cpp`, `gnomedisplays.cpp`) only has `read()`, `apply()` and its traits, so a new desktop is one new file and one line in `displaybackends.cpp`.
