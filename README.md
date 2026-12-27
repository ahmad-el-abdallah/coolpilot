<p align="center">
  <img src="window/icons/coolpilot.png" width="128" height="128" alt="CoolPilot icon">
</p>

<p align="center">
  <img src="docs/banner.png" alt="CoolPilot: a control panel that keeps your Linux laptop cool, quiet and stable" width="100%">
</p>

<p align="center">
  <a href="https://github.com/ahmad-el-abdallah/coolpilot/actions/workflows/ci.yml"><img src="https://github.com/ahmad-el-abdallah/coolpilot/actions/workflows/ci.yml/badge.svg" alt="CI"></a>
  <a href="LICENSE.md"><img src="https://img.shields.io/badge/license-MIT-blue" alt="MIT license"></a>
</p>

# CoolPilot

A local control panel for **laptops on Linux**: power modes, CPU frequency and power
limits, GPU limits, fan curves, battery charge limit, profiles that survive reboots, and
built-in tools for diagnosing random freezes / resets.

It works best on **ASUS TUF / ROG** laptops (fan curves, CPU/GPU power limits and GPU boost come
from the kernel's ASUS drivers). On other laptops the generic parts still work — CPU boost and
frequency, energy preference, battery charge limit (where supported), sensors and crash
diagnostics — and anything the machine doesn't expose simply shows as "not supported".

It was born on an ASUS TUF A15 (FA507NVR) with an intermittent hardware fault (freezes when
moved under load), so it also includes a configurable **Stability mode** that keeps the machine
cool and steady to reduce freezes until it is repaired.

> ⚠️ This tool changes firmware power limits and fan curves. Everything is range-checked
> against what the firmware allows, but use it at your own risk.

---

## Screenshots

<table>
  <tr>
    <td width="50%"><img src="docs/screenshots/dashboard.png" alt="Dashboard: live temperatures, clocks, fans and battery, with Stability mode on"><br><sub><b>Dashboard</b>: live sensors, Stability mode and quick mode switch</sub></td>
    <td width="50%"><img src="docs/screenshots/history.png" alt="History: 30 days of temperatures with crash markers, cooler and crash-free after Stability mode was turned on"><br><sub><b>History</b>: 30 days of temperatures and crashes, before and after Stability mode</sub></td>
  </tr>
  <tr>
    <td><img src="docs/screenshots/stability.png" alt="Stability mode page with presets and per-section Default / Stability choices"><br><sub><b>Stability mode</b>: pick exactly which protections to use</sub></td>
    <td><img src="docs/screenshots/fans.png" alt="Fans page: Default, Stability and Custom fan modes and a curve editor"><br><sub><b>Fans</b>: fan modes that stick, drag-and-drop curve editor</sub></td>
  </tr>
  <tr>
    <td><img src="docs/screenshots/input.png" alt="Input & Keyboard page: touchpad and mouse sensitivity, Hyprland input.lua export/import, and keyboard RGB color/effect/speed"><br><sub><b>Input & Keyboard</b>: touchpad/mouse speed, Hyprland input.lua, keyboard RGB lighting</sub></td>
    <td><img src="docs/screenshots/alerts.png" alt="Alerts page: desktop alerts with a switch for each one"><br><sub><b>Alerts</b>: desktop notifications, each one can be switched off</sub></td>
  </tr>
  <tr>
    <td><img src="docs/screenshots/displays.png" alt="Displays page: drag-and-drop monitor arrangement, resolution, scale, duplicate and extend"><br><sub><b>Displays</b>: drag-and-drop monitor arrangement, like Windows' display settings</sub></td>
    <td><img src="docs/screenshots/workspaces.png" alt="Workspaces page: a grid of 10 Hyprland workspaces with window cards you can drag between them"><br><sub><b>Workspaces</b>: switch workspaces or drag windows between them, without leaving CoolPilot</sub></td>
  </tr>
  <tr>
    <td colspan="2"><img src="docs/screenshots/report.png" alt="Repair report for the service center"><br><sub><b>Repair report</b>: everything the service center needs, as PDF or HTML</sub></td>
  </tr>
</table>

<sub>Screenshots use example data from the demo server (see [Development](docs/development.md)), not a real machine.</sub>

---

## Features

| Page | What you can do |
|---|---|
| **Dashboard** | Live CPU / GPU / RAM / SSD temperatures, clocks, fans, battery draw. One-click Stability mode and performance modes. **Reset everything to default** (first-boot state). |
| **Stability mode** | Pick exactly which protections to use (silent mode, no boost, GHz cap, CPU/GPU power limits, charge limit, cooler fans). Each one explains what it helps and what it costs. Presets: Light / Recommended / Maximum. Applies live, restores your previous values when turned off. |
| **Power & CPU** | Silent / Balanced / Turbo, CPU boost on/off, max & min CPU frequency (GHz), energy preference, CPU power limits PL1/PL2/PL3. |
| **Fans** | Fan mode buttons: **Default** (factory), **Stability** (steady, never-stop curve) or **Performance** (starts earlier and runs faster, for long heavy loads). Drag-and-drop 8-point curve editor per fan. The choice sticks across reboot, sleep and mode changes. |
| **GPU** | NVIDIA Dynamic Boost and temperature target, live GPU stats (doesn't wake a sleeping GPU). |
| **Battery & Display** | Charge limit (e.g. 80%, sticks across reboot like the Fans page mode), battery health, screen brightness, keyboard backlight, panel overdrive. |
| **Input & Keyboard** | Touchpad and mouse sensitivity, applied straight to your desktop session (Hyprland, Sway, GNOME, KDE Plasma or X11 — whichever is running). On Hyprland, export your `input.lua` to share with other Omarchy users or apply one someone shared with you. Keyboard RGB: color (swatches or a picker), effect (static, breathing, color cycle, strobe) and speed, on ASUS keyboards that expose it. |
| **Displays** | Like Windows' display settings, on Hyprland, GNOME, KDE Plasma, Sway and X11: drag the numbered displays to where they stand, **duplicate**, **extend** or show only on one, choose the main display, scale, resolution, refresh rate and orientation. A change undoes itself after 15 seconds unless you keep it, and every set of monitors remembers its arrangement. |
| **Workspaces** *(Hyprland only)* | See all 10 workspaces and their windows at a glance. Click one to switch to it, or drag a window card to move it to another workspace (including an empty one) without jumping your view away from what you're doing. |
| **Night Light** *(Hyprland only)* | Off / Permanent / Schedule blue-light filter via Hyprland's own `hyprsunset` daemon: one fixed color temperature, or two time-of-day slots (day and night) that switch automatically. Starts `hyprsunset` for you if it isn't already running. Coexists with Omarchy's own night light toggle and keybind — both ultimately talk to the same daemon. |
| **Processes** | See which programs use the most memory (sort and filter), swap use, and free cached memory with one button. |
| **Docker** | Start and stop Docker itself and choose whether it starts at boot. Containers grouped by app, with start / stop / restart, auto-start, logs and details; live resource use; images, networks and volumes; disk clean-up. |
| **Set up Vibe** | Install, update, open or remove [Vibe](https://github.com/ahmad-el-abdallah/vibe), a desktop app for your code projects: all your GitHub repositories, cloned into one folder with its own icon. Removing it leaves your projects alone. |
| **Omo Agent** | Set up and open [Omo Agent](https://github.com/ahmad-el-abdallah/omo-agent), a local LLM engine: what is installed, which models you have, and which one is the default. |
| **Wipe files** | Overwrite files, folders, trash items or a drive's free space before deleting them, and see beforehand how sure it can be that they are gone. Needs the optional helper (see [Requirements](#requirements)). |
| **Alerts** | Desktop notifications when the CPU gets too hot, when Stability mode turns off, when the battery is low, and after a freeze or unexpected restart. Turn all alerts off at once or each one separately, set the temperature threshold, send a test alert, and see recent alerts. Works with any desktop that shows notifications (GNOME, KDE, Hyprland/mako, Sway, …). |
| **Profiles & backup** | Built-in Stability, Quiet, Balanced, Performance, **Gaming** (Turbo, full boost, highest power limits the firmware allows, maximum GPU boost, cooler fan curve) and **Factory defaults** (Balanced on battery, Turbo on the charger, switching by itself). Save your own, apply them, or set one to apply at every boot. **Export all settings to one file** and import them after a reinstall, on another distro or on another laptop (values are fitted to the new machine's limits). |
| **History & black box** | An always-on recorder writes temperatures, load, fans and power to disk every 2 s. After a freeze or reset you see **what the laptop was doing in its last 2 minutes**, plus charts over 6 hours to 90 days with crash markers and Stability-mode periods. |
| **Repair report** | One document for the service center: device & serial, warranty, your symptom description, crash timeline with black-box readings, CPU machine-check errors and stress-test results. Print / save as PDF or download as HTML. Sessions you powered off on purpose can be left out. |
| **Crash diagnostics** | Run CPU / RAM / GPU / SSD / idle stress tests while logging sensors to disk every 0.5 s (the log survives a freeze), mark which area of the laptop you're pressing, read the crash report, see which past sessions ended in a crash. |
| **System** | Model, serial, BIOS, kernel, and your warranty info (entered by you, stored locally). |

`Ctrl+K` (or `/`) opens a search over every page, setting and action.

---

## Requirements

Works on **any Linux distribution with systemd or OpenRC** — Arch / Manjaro / EndeavourOS, Debian /
Ubuntu / Mint / Pop!_OS, Fedora, openSUSE, Alpine, Gentoo, Artix (OpenRC variant), Devuan and others —
with any desktop (GNOME, KDE, Hyprland, Sway, X11 or Wayland).

| Needed | Why |
|---|---|
| **systemd or OpenRC** | runs the panel and re-applies settings after boot / sleep |
| **CMake, a C++20 compiler, Qt 6.4+ and SQLite headers** | `install.sh` builds CoolPilot from source (service, window, `coolpilot` command, status bar, Wipe files helper) and adds these on Arch, Debian / Ubuntu, Fedora, openSUSE and Alpine; elsewhere it tells you what to install |
| **A laptop** — ideally ASUS TUF / ROG | the ASUS-specific features use the kernel's `asus-wmi` / `asus-armoury` drivers; AMD or Intel CPU, NVIDIA or no dGPU |

There is no web page any more: CoolPilot is its own window (`coolpilot`, or the app launcher).

Optional tools (crash tests and extra readings): `stress-ng`, `glmark2`,
`nvidia-smi` (comes with the NVIDIA driver), `power-profiles-daemon`.

**Install the requirements for your distro** (`sudo ./install.sh` adds the build tools and Qt itself where it can; `./install.sh --check` shows what is missing):

```bash
# Arch / Manjaro / EndeavourOS
sudo pacman -S --needed git stress-ng glmark2 power-profiles-daemon

# Debian / Ubuntu / Mint / Pop!_OS
sudo apt install git stress-ng glmark2 power-profiles-daemon

# Fedora
sudo dnf install git stress-ng glmark2

# openSUSE
sudo zypper install git stress-ng glmark2 power-profiles-daemon

# Alpine
sudo apk add git stress-ng glmark2

# Gentoo (also: dev-build/cmake dev-qt/qtbase dev-qt/qtdeclarative dev-qt/qtsvg dev-qt/qtwayland dev-db/sqlite)
sudo emerge dev-vcs/git sys-apps/stress-ng media-libs/glmark2
```

Package names can differ slightly between releases, and some distros split glmark2 into separate
X11 / Wayland / ES2 builds — any of them works.

**What depends on your kernel / model** — anything missing just shows as "not supported":

| Feature | Needs |
|---|---|
| Silent / Balanced / Turbo | `platform_profile` (all recent kernels) |
| CPU & GPU power limits, GPU Dynamic Boost | the `asus-armoury` driver (recent kernels) |
| Custom fan curves | `asus_custom_fan_curve` (kernel 5.17+, most TUF/ROG models) |
| CPU boost switch | AMD (`amd-pstate` / `acpi-cpufreq`) or Intel (`intel_pstate`) |
| Keyboard RGB color/effect | `kbd_rgb_mode` (asus-wmi, most TUF/ROG models) — write-only, so CoolPilot remembers the last value it set |
| Touchpad/mouse sensitivity | a supported desktop session: Hyprland and Sway are applied directly; GNOME and KDE Plasma persist on their own; X11 falls back to `xinput` |
| Displays | a Hyprland, GNOME, KDE Plasma, Sway or X11 session; on Sway, duplicating needs `wl-mirror` |
| Workspaces | a Hyprland session — not available on Sway, GNOME, KDE Plasma or X11 |
| Night Light | a Hyprland session, same as Workspaces — plus the `hyprsunset` binary (ships with Omarchy) |

Not supported: distros whose init system is neither systemd nor OpenRC (e.g. Void/runit,
s6, dinit), and NixOS through the installer (paths like `/opt` and `/etc/systemd/system` —
or `/etc/init.d`, on OpenRC — are managed declaratively there).

---

## Install

```bash
git clone https://github.com/ahmad-el-abdallah/coolpilot.git
cd coolpilot
./install.sh --check      # optional: checks this system and tells you what's missing
sudo ./install.sh
```

Then launch **CoolPilot** from your app launcher, or run `coolpilot`: it opens in its own light Qt window. There is no web page
and nothing listens on a network port: the window, the `coolpilot` command and the status bar talk to the service on a Unix socket.

`install.sh` will:

1. check the system (CMake, a C++ compiler, Qt 6.4+, SQLite headers, drivers, optional tools, conflicting services) and install the
   build tools and Qt with your package manager if they're missing (on Gentoo it only prints the command),
2. **build** the service, the window, the `coolpilot` command, the status bar program and the Wipe files helper in a temporary folder,
   before touching anything: if a build fails, the old install keeps running,
3. stop the old service, then copy the programs to `/opt/coolpilot/libexec/` (`--no-window` leaves out the window),
4. create a token file in `/etc/coolpilot/token` if there is none (not used by this version),
5. install and enable the services (systemd units, or OpenRC init scripts on Alpine/Gentoo/Artix/...):
   - `coolpilot` — the service (socket `/run/coolpilot/socket`, only you and root may talk to it)
   - `coolpilot-boot` — re-applies your "apply at boot" profile and fan mode after boot
   - `coolpilot-resume` — re-applies after sleep, when the charger is plugged / unplugged, and
     whenever the performance mode changes from any source - Fn+F5, another tool, not just
     CoolPilot itself (via two udev rules; ASUS firmware reloads its own fan curves and power
     limits each time)
6. copy the crash-test scripts to `~/crashdiag` (existing logs are left alone),
7. add a "CoolPilot" launcher entry.

### Other tools that manage the same settings

`asusctl` (`asusd`), TLP, auto-cpufreq, TuneD and laptop-mode-tools also change power modes,
CPU boost, fan curves or charge limits, and can silently undo changes made here. The installer
and the Dashboard warn when one of them is running — use one tool for these settings, e.g.
`sudo systemctl disable --now tlp` (systemd) or `sudo rc-update del tlp && sudo rc-service tlp stop` (OpenRC).

### Update

Pull the new code and run the installer again — restarting the service alone does **not**
pick up new code, because the service runs the copy in `/opt/coolpilot/libexec`:

```bash
git pull
sudo ./install.sh
```

Coming from the old name (**tuf-control**)? The same installer moves your saved settings from
`/etc/tuf-control` to `/etc/coolpilot` and removes the old services and folders.

### Uninstall

```bash
sudo ./uninstall.sh
```

Removes the services, udev rule, `/opt/coolpilot` and the launcher entry, and asks whether to
delete your saved profiles in `/etc/coolpilot`. Hardware settings return to firmware defaults
on the next reboot (or use **Dashboard → Reset everything to default** first).

---

## Terminal command and status bar

The installer adds a `coolpilot` command:

```bash
coolpilot                        # open the CoolPilot window
coolpilot status                 # what the laptop is doing
coolpilot stability on|off|toggle
coolpilot mode silent|balanced|turbo|next
coolpilot fans default|stability|performance
coolpilot profile [name]         # list profiles, or apply one
coolpilot gaming                 # Gaming mode: best performance
coolpilot charge full|cancel|80  # "charge to 100% once", or set the limit
coolpilot display extend|duplicate|internal|external  # like Win+P
coolpilot alerts [on|off|test]   # desktop alerts: show, switch on/off, send a test
coolpilot export [file]          # save all settings to a file (or print them)
coolpilot import <file>          # restore settings from an exported file
coolpilot bar                    # one-line JSON for status bars
coolpilot open                   # open the window
coolpilot help                   # every command
```

**Omarchy bar** — add to `bar.layout.right` in `~/.config/omarchy/shell.json`:

```json
{ "id": "coolpilot", "type": "command", "exec": "/usr/local/bin/coolpilot bar", "interval": 5,
  "onClick": "coolpilot open", "onRightClick": "coolpilot stability toggle", "onMiddleClick": "coolpilot mode next" }
```

**Waybar** — the same output works as a custom module:

```json
"custom/coolpilot": { "exec": "coolpilot bar", "return-type": "json", "interval": 5,
  "on-click": "coolpilot open", "on-click-right": "coolpilot stability toggle", "on-click-middle": "coolpilot mode next" }
```

The widget shows the CPU temperature, is highlighted while Stability mode is on, shows ⚠ after an
unseen crash, and never wakes a sleeping NVIDIA GPU.

## Usage tips

- **Stability mode** is a workaround, not a fix: less heat and current means less flexing of the
  board and its solder joints. Turn it on from the Dashboard or configure it on its own page;
  enable *Turn on at every boot* to keep it.
- **On battery** the firmware lowers limits (e.g. GPU Dynamic Boost is locked to 0 W, CPU
  limits max 65 W instead of 80 W). The app fits your values into the current range and shows
  locked settings as 🔒 instead of failing.
- **Crash tests:** start a test on *Crash diagnostics*, wait ~2 minutes, then press or lift
  the laptop while clicking the matching area on the screen. After a freeze and reboot, open
  *Crash report* — the last log lines show the moment it died.
- The crash-test script also works without the app:

  ```bash
  ~/crashdiag/crashdiag.sh test cpu 15     # idle | cpu | ram | gpu | disk | all
  ~/crashdiag/crashdiag.sh report          # after a crash + reboot
  ```

---

## Security

The service must run as **root** to write to sysfs, so it is locked down:

- **no network port at all**: it listens on a Unix socket, `/run/coolpilot/socket`;
- it checks **who is calling** (the kernel tells it): only root and the account CoolPilot was installed for may talk to it, anyone
  else gets a 403;
- **it trusts that account:** any program running as you can change settings (only the whitelisted ones) — as the window itself can;
- only a **whitelist of settings** can be written, each validated against its type and the
  firmware's live min/max (`service/src/settings.cpp`, `sysfs.cpp`); nothing accepts raw file paths;
- crash tests run as your normal user, not root.

---

## Project structure

```
service/                 coolpilotd: the root service (C++, Qt Core + Network + SQLite): socket, hardware, black box, alerts, displays, Docker
window/                  coolpilot-window: the Qt Quick window (all 21 pages); src/qml/ has the pages; icons/
cli/                     coolpilot-cli: the `coolpilot` command
bar/                     coolpilot-bar: `coolpilot bar` for status bars (a few ms per run)
wipe/                    coolpilot-wipe: the helper of the Wipe files page
tests/contract/          the tests of the service and the command, on a fake machine
crashdiag/               stand-alone crash-test script
systemd/  openrc/        services and udev rules for each init system
ci/                      C++ build and tests, install tests on several distros, the downgrade test
docs/                    documentation
install.sh  uninstall.sh
```

**Where to look:** to change a page, start from `<Name>Page.qml` in `window/src/qml/` (the page list is in `Main.qml`).
To follow a call, find its URL in `service/src/api.cpp`, which names the function that does the work.
[Development](docs/development.md#project-layout) lists the files one by one.

### Naming rules

| What | Rule | Example |
|---|---|---|
| C++ files | lowercase, one word or joined, named after the feature | `chargelimit.cpp`, `displaylayout.cpp` |
| Classes | `PascalCase` | `Poller`, `Client` |
| Pages | `<Name>Page.qml` | `FansPage.qml` |
| Parts and helpers of the window | `PascalCase.qml`, shared arithmetic `PascalCase.js` | `FanCurveEditor.qml`, `Format.js` |
| Contract tests | `test_<feature>.py` | `test_charge_limit.py` |
| API URLs | `/api/<area>/…`, words joined with `-` | `/api/wipe-files/trash` |

- Code used by one page stays next to it. It becomes its own `.qml` or `.js` file when a second page needs it.
- **Never rename** API URLs, page ids (`fans`), `COOLPILOT_* environment variables, keys in the saved JSON files or
  database columns: installed copies, bookmarks and backups depend on them. This is why Omo Agent still uses its old name in
  `/api/omega-agent` and the page id `omega-agent`.

---

## More documentation

- [Troubleshooting](docs/troubleshooting.md): fixes for common problems
- [Dual boot with Windows](docs/windows.md): the same Stability settings in G-Helper
- [Development](docs/development.md): how it works, project layout, tests and CI
- [Architecture](docs/architecture.md): the programs, the socket, what it costs, the decisions

---

## License

[MIT](LICENSE.md)
