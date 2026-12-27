<p align="center">
  <img src="window/icons/coolpilot.png" width="128" height="128" alt="CoolPilot icon">
</p>

<p align="center">
  <img src="docs/banner.png" alt="CoolPilot: a control panel that keeps your Linux laptop cool, quiet and stable" width="100%">
</p>

<p align="center">
  <a href="https://github.com/ahmad-el-abdallah/coolpilot/actions/workflows/ci.yml"><img src="https://github.com/ahmad-el-abdallah/coolpilot/actions/workflows/ci.yml/badge.svg" alt="CI"></a>
  <a href="LICENSE.md"><img src="https://img.shields.io/badge/license-MIT-blue" alt="MIT license"></a>
  <img src="https://img.shields.io/badge/C%2B%2B20-Qt%206-41cd52" alt="C++20 and Qt 6">
</p>

# CoolPilot

**A native control panel for Linux laptops.** Power modes, CPU frequency and power limits, GPU limits, fan curves,
battery charge limit, profiles that survive reboots, desktop settings (displays, workspaces, night light, touchpad speed),
Docker, and built-in tools for finding out why a laptop freezes or resets at random.

It is written in **C++20 and Qt 6**: a small background service that runs as root and writes to the hardware, and a
light Qt Quick window that runs as you and is gone when you close it. No browser, no web server, no Python, no Electron.

It works best on **ASUS TUF / ROG** laptops (fan curves, CPU/GPU power limits and GPU boost come from the kernel's ASUS
drivers). On other laptops the generic parts still work (CPU boost and frequency, energy preference, battery charge limit
where supported, sensors, displays, crash diagnostics) and anything the machine doesn't expose simply shows as "not supported".

It was born on an ASUS TUF A15 (FA507NVR) with an intermittent hardware fault (freezes when moved under load), so it also
has a configurable **Stability mode** that keeps the machine cool and steady to reduce freezes until it is repaired.

> ⚠️ This tool changes firmware power limits and fan curves. Everything is range-checked against what the firmware allows,
> but use it at your own risk.

**Contents:** [Screenshots](#screenshots) · [Features](#features) · [Requirements](#requirements) · [Install](#install) ·
[Using it](#using-it) · [Terminal command and status bar](#terminal-command-and-status-bar) · [Update, uninstall and go back](#update-uninstall-and-go-back) ·
[Security](#security) · [How it works](#how-it-works) · [Building and testing](#building-and-testing) · [Project structure](#project-structure)

---

## Screenshots

<table>
  <tr>
    <td width="50%"><img src="docs/screenshots/dashboard.png" alt="Dashboard: live temperatures, clocks, fans and battery, with Stability mode on"><br><sub><b>Dashboard</b>: live sensors, Stability mode and a quick switch between performance modes</sub></td>
    <td width="50%"><img src="docs/screenshots/history.png" alt="History: the black box, crashes with what the laptop was doing, and charts"><br><sub><b>History</b>: the black box recorder, crashes and charts from 6 hours to 90 days</sub></td>
  </tr>
  <tr>
    <td><img src="docs/screenshots/stability.png" alt="Stability mode page with presets and per-section Default / Stability choices"><br><sub><b>Stability mode</b>: pick exactly which protections to use</sub></td>
    <td><img src="docs/screenshots/fans.png" alt="Fans page: Default, Stability and Custom fan modes and a curve editor"><br><sub><b>Fans</b>: fan modes that stick, drag-and-drop curve editor</sub></td>
  </tr>
  <tr>
    <td><img src="docs/screenshots/power.png" alt="Power and CPU page: performance mode, boost, frequency and CPU power limits"><br><sub><b>Power &amp; CPU</b>: performance mode, boost, frequency, power limits</sub></td>
    <td><img src="docs/screenshots/displays.png" alt="Displays page: drag-and-drop monitor arrangement, resolution, scale, duplicate and extend"><br><sub><b>Displays</b>: drag-and-drop arrangement, like Windows' display settings</sub></td>
  </tr>
  <tr>
    <td><img src="docs/screenshots/input.png" alt="Input and Keyboard page: touchpad and mouse speed, keyboard RGB"><br><sub><b>Input &amp; Keyboard</b>: touchpad/mouse speed, keyboard RGB lighting</sub></td>
    <td><img src="docs/screenshots/workspaces.png" alt="Workspaces page: a grid of workspaces with window cards you can drag between them"><br><sub><b>Workspaces</b>: switch workspaces or drag windows between them</sub></td>
  </tr>
  <tr>
    <td><img src="docs/screenshots/docker.png" alt="Docker page: containers grouped by app with start, stop and logs"><br><sub><b>Docker</b>: containers, images, networks, volumes and clean-up</sub></td>
    <td><img src="docs/screenshots/alerts.png" alt="Alerts page: desktop alerts with a switch for each one"><br><sub><b>Alerts</b>: desktop notifications, each one can be switched off</sub></td>
  </tr>
  <tr>
    <td><img src="docs/screenshots/wipe.png" alt="Wipe files page: overwrite files and free space before deleting them"><br><sub><b>Wipe files</b>: overwrite before deleting, and see how sure it can be</sub></td>
    <td><img src="docs/screenshots/report.png" alt="Repair report for the service center"><br><sub><b>Repair report</b>: everything a service center needs, as one document</sub></td>
  </tr>
</table>

<sub>The screenshots use example data (`window/tests/screenshots.py` makes them), not a real machine, and take the colours of the
Omarchy theme of whoever made them.</sub>

---

## Features

The window has 21 pages, and `Ctrl+K` (or `/`) searches every page, setting and action.

| Page | What you can do |
|---|---|
| **Dashboard** | Live CPU / GPU / RAM / SSD temperatures, clocks, fans, battery draw. One-click Stability mode and performance modes. **Reset everything to default** (first-boot state). |
| **Stability mode** | Pick exactly which protections to use (silent mode, no boost, GHz cap, CPU/GPU power limits, charge limit, cooler fans). Each one explains what it helps and what it costs. Presets: Light / Recommended / Maximum. Applies live, restores your previous values when turned off. |
| **Power & CPU** | Silent / Balanced / Turbo, CPU boost on/off, max & min CPU frequency (GHz), energy preference, CPU power limits PL1/PL2/PL3. |
| **Fans** | Fan mode buttons: **Default** (factory), **Stability** (steady, never-stop curve) or **Performance** (starts earlier and runs faster, for long heavy loads). Drag-and-drop 8-point curve editor per fan. The choice sticks across reboot, sleep and mode changes. |
| **GPU** | NVIDIA Dynamic Boost and temperature target, live GPU stats (doesn't wake a sleeping GPU), and which GPU draws the desktop. |
| **Battery & Display** | Charge limit (e.g. 80%, sticks across reboot), "charge to 100% once", battery health, screen brightness, keyboard backlight, panel overdrive. |
| **Input & Keyboard** | Touchpad and mouse sensitivity, applied straight to your desktop session (Hyprland, Sway, GNOME, KDE Plasma or X11, whichever is running). On Hyprland, export your `input.lua` to share with other Omarchy users or apply one someone shared with you. Keyboard RGB: colour, effect (static, breathing, colour cycle, strobe) and speed, on ASUS keyboards that expose it. |
| **Displays** | Like Windows' display settings, on Hyprland, GNOME, KDE Plasma, Sway and X11: drag the numbered displays to where they stand, **duplicate**, **extend** or show only on one, choose the main display, scale, resolution, refresh rate and orientation. A change undoes itself after 15 seconds unless you keep it, and every set of monitors remembers its arrangement. **Identify** draws a number on each screen. |
| **Workspaces** *(Hyprland only)* | See all 10 workspaces and their windows at a glance. Click one to switch to it, or drag a window card to another workspace without jumping your view away. |
| **Night Light** *(Hyprland only)* | Off / Permanent / Schedule blue-light filter through Hyprland's own `hyprsunset` daemon: one fixed colour temperature, or day and night slots that switch by themselves. Starts `hyprsunset` for you. |
| **Processes** | Which programs use the most memory (sort and filter), swap use, and free cached memory with one button. |
| **Docker** | Start and stop Docker itself and choose whether it starts at boot. Containers grouped by app, with start / stop / restart, auto-start, logs, details and running a command; live resource use; images, networks and volumes; disk clean-up. |
| **Set up Vibe** | Install, update, open or remove [Vibe](https://github.com/ahmad-el-abdallah/vibe), a desktop app for your code projects. Removing it leaves your projects alone. |
| **Omo Agent** | Set up and open [Omo Agent](https://github.com/ahmad-el-abdallah/omo-agent), a local LLM engine: what is installed, which models you have, and which one is the default. |
| **Wipe files** | Overwrite files, folders, trash items or a drive's free space before deleting them, find deleted files on a disk image, and see beforehand how sure it can be that they are gone. |
| **Alerts** | Desktop notifications when the CPU gets too hot, when Stability mode turns off, when the battery is low, and after a freeze or unexpected restart. Switch all or each one off, set the temperature threshold, send a test alert, see recent alerts. Works with any desktop that shows notifications. |
| **Profiles & backup** | Built-in Stability, Quiet, Balanced, Performance, **Gaming** and **Factory defaults** profiles. Save your own, apply them, or set one to apply at every boot. **Export all settings to one file** and import them after a reinstall, on another distro or on another laptop (values are fitted to the new machine's limits). |
| **History & black box** | An always-on recorder writes temperatures, load, fans and power to disk every 2 s. After a freeze or reset you see **what the laptop was doing in its last 2 minutes**, plus charts over 6 hours to 90 days with crash markers and Stability-mode periods. |
| **Repair report** | One document for the service center: device and serial, warranty, your symptom description, crash timeline with black-box readings, CPU machine-check errors and stress-test results. Save it as HTML (print it to PDF). |
| **Crash diagnostics** | Run CPU / RAM / GPU / SSD / idle stress tests while logging sensors to disk every 0.5 s (the log survives a freeze), mark which area of the laptop you're pressing, read the crash report, see which past sessions ended in a crash. |
| **System** | Model, serial, BIOS, kernel, and your warranty info (entered by you, stored locally). |

---

## Requirements

Works on **any Linux distribution with systemd or OpenRC**, with any desktop (GNOME, KDE, Hyprland, Sway, X11 or Wayland).

| Needed | Why |
|---|---|
| **systemd or OpenRC** | runs the service and re-applies settings after boot / sleep |
| **CMake, a C++20 compiler (g++), make** | the installer builds CoolPilot from source on your machine |
| **Qt 6.4 or newer**: base, declarative (Qt Quick), svg, wayland | the window, the service and the command (Debian and Ubuntu also need the `qml6-module-*` packages) |
| **SQLite** with its headers | the black box history |
| **A laptop**, ideally ASUS TUF / ROG | the ASUS-specific features use the kernel's `asus-wmi` / `asus-armoury` drivers; AMD or Intel CPU, NVIDIA or no dGPU |
| `git` | to download CoolPilot |

You don't have to install the build tools and Qt by hand: **`sudo ./install.sh` installs them for you** on Arch, Debian / Ubuntu,
Fedora, openSUSE and Alpine, and prints the exact command on every other distro. `./install.sh --check` shows what is missing without
changing anything.

**Qt 6.4 is the minimum.** That is Debian 12 and Ubuntu 24.04 or newer. Ubuntu 22.04 and Linux Mint 21 ship Qt 6.2, which is too old.

**Tested in CI on every push** (install, use, uninstall in a container): Arch, Ubuntu 24.04, Debian stable, Fedora, openSUSE
Tumbleweed (systemd) and Alpine 3.20 (OpenRC). The C++ programs also build on x86_64 and aarch64, and the tests run with
AddressSanitizer and UndefinedBehaviorSanitizer on.

Optional tools: `stress-ng` and `glmark2` (crash tests), `nvidia-smi` (comes with the NVIDIA driver), `power-profiles-daemon`,
`docker` (Docker page), `hyprsunset` (Night Light), `wl-mirror` (duplicating displays on Sway), The Sleuth Kit (`fls`, `icat`; finding
deleted files).

**What depends on your kernel / model**: anything missing just shows as "not supported".

| Feature | Needs |
|---|---|
| Silent / Balanced / Turbo | `platform_profile` (all recent kernels) |
| CPU & GPU power limits, GPU Dynamic Boost | the `asus-armoury` driver (recent kernels) |
| Custom fan curves | `asus_custom_fan_curve` (kernel 5.17+, most TUF/ROG models) |
| CPU boost switch | AMD (`amd-pstate` / `acpi-cpufreq`) or Intel (`intel_pstate`) |
| Keyboard RGB colour/effect | `kbd_rgb_mode` (asus-wmi, most TUF/ROG models), write-only, so CoolPilot remembers the last value it set |
| Touchpad/mouse sensitivity | a supported desktop session: Hyprland and Sway are applied directly; GNOME and KDE Plasma persist on their own; X11 falls back to `xinput` |
| Displays | a Hyprland, GNOME, KDE Plasma, Sway or X11 session; on Sway, duplicating needs `wl-mirror` |
| Workspaces, Night Light | a Hyprland session (Night Light also needs the `hyprsunset` binary, which ships with Omarchy) |

Not supported: distros whose init system is neither systemd nor OpenRC (Void/runit, s6, dinit), and NixOS through the installer
(`/opt`, `/etc/systemd/system` and `/etc/init.d` are managed declaratively there).

---

## Install

```bash
git clone https://github.com/ahmad-el-abdallah/coolpilot.git
cd coolpilot
./install.sh --check      # optional: checks this system and tells you what is missing
sudo ./install.sh         # builds everything, then installs it
```

Then open **CoolPilot** from your app launcher, or run `coolpilot` in a terminal.

The first install compiles five small programs and takes a few minutes. Run the installer **from your normal account with `sudo`**,
not from a root shell: the account that runs `sudo` is the one CoolPilot is installed for (the only non-root account that may talk to
the service, and the one whose desktop it controls).

### Per distribution

You only need `git` first; the installer adds the rest. If you prefer to install the build tools and Qt yourself, this is the exact
list it uses:

| Distribution | Install the build tools and Qt yourself (optional) |
|---|---|
| **Arch**, Manjaro, EndeavourOS, **Omarchy** | `sudo pacman -S --needed git cmake gcc make qt6-base qt6-declarative qt6-svg qt6-wayland sqlite` |
| **Debian 12+**, **Ubuntu 24.04+**, Linux Mint 22+, Pop!_OS 24.04+ | `sudo apt install git cmake g++ make qt6-base-dev qt6-declarative-dev qt6-svg-dev qt6-wayland libsqlite3-dev qml6-module-qtqml qml6-module-qtqml-workerscript qml6-module-qtquick qml6-module-qtquick-controls qml6-module-qtquick-layouts qml6-module-qtquick-shapes qml6-module-qtquick-templates qml6-module-qtquick-window` |
| **Fedora**, RHEL-like with Qt 6.4+ | `sudo dnf install git cmake gcc-c++ make qt6-qtbase-devel qt6-qtdeclarative-devel qt6-qtsvg-devel qt6-qtwayland sqlite-devel` |
| **openSUSE** Tumbleweed / Leap with Qt 6.4+ | `sudo zypper install git cmake gcc-c++ make qt6-base-devel qt6-declarative-devel qt6-svg-devel qt6-wayland sqlite3-devel` |
| **Alpine** (OpenRC) | `sudo apk add git bash cmake g++ make qt6-qtbase-dev qt6-qtdeclarative-dev qt6-qtsvg-dev qt6-qtwayland sqlite-dev` |
| **Gentoo**, Artix (OpenRC), Devuan | the installer doesn't install packages here, it prints what is missing. Gentoo: `sudo emerge dev-vcs/git dev-build/cmake dev-qt/qtbase dev-qt/qtdeclarative dev-qt/qtsvg dev-qt/qtwayland dev-db/sqlite`, then run the installer |
| Anything else with systemd or OpenRC | install CMake, a C++ compiler, make, Qt 6.4+ (base, declarative, svg, wayland) and the SQLite headers with your package manager, then run the installer |

Optional extras for the crash tests and more readings:

```bash
sudo pacman -S --needed stress-ng glmark2 power-profiles-daemon        # Arch
sudo apt install stress-ng glmark2 power-profiles-daemon               # Debian / Ubuntu
sudo dnf install stress-ng glmark2                                     # Fedora
sudo zypper install stress-ng glmark2 power-profiles-daemon            # openSUSE
sudo apk add stress-ng glmark2                                         # Alpine
sudo emerge sys-apps/stress-ng media-libs/glmark2                      # Gentoo
```

Package names can differ slightly between releases, and some distros split glmark2 into separate X11 / Wayland / ES2 builds:
any of them works.

### What the installer does

1. checks the system (init system, CMake, compiler, Qt 6.4+, SQLite headers, drivers, optional tools, conflicting services), and
   installs the build tools and Qt with your package manager if they are missing;
2. **builds** the service, the window, the `coolpilot` command, the status bar program and the Wipe files helper in a temporary
   folder, before touching anything: **if a build fails, the old install keeps running**;
3. stops the old service, then copies the programs to `/opt/coolpilot/libexec/`;
4. installs and enables the services (systemd units, or OpenRC init scripts):
   - `coolpilot`: the service (socket `/run/coolpilot/socket`, only you and root may talk to it)
   - `coolpilot-boot`: re-applies your "apply at boot" profile and fan mode after boot
   - `coolpilot-resume`: re-applies after sleep, when the charger is plugged / unplugged, and whenever the performance mode changes
     from any source (Fn+F5, another tool, not just CoolPilot), through two udev rules, because ASUS firmware reloads its own fan
     curves and power limits each time;
5. writes `/usr/local/bin/coolpilot`, copies the crash-test script to `~/crashdiag` (existing logs are left alone), and adds a
   "CoolPilot" launcher entry and icon;
6. keeps what is already in `/etc/coolpilot` (settings, profiles, Stability setup) and `/var/lib/coolpilot` (black box history).

Options: `./install.sh --check` (look only, no root), `sudo ./install.sh --no-window` (service, `coolpilot` command and status bar
only, for a machine without a desktop or without Qt Quick).

If the Wipe files helper doesn't build (for example on Alpine 3.20, whose C library headers are too old for it), the installer says so
and that page stays off; everything else works.

### Without the installer (build by hand)

```bash
for d in service cli bar wipe; do cmake -S $d -B $d/build -DCMAKE_BUILD_TYPE=Release && cmake --build $d/build -j"$(nproc)"; done
cmake -S window -B window/build -DCMAKE_BUILD_TYPE=Release && cmake --build window/build --target coolpilot-window -j"$(nproc)"

# try it as a normal user: reads work, writes fail (nothing reaches your hardware)
COOLPILOT_SOCKET=/tmp/cp.sock COOLPILOT_CONFIG_DIR=/tmp/cp-conf COOLPILOT_DATA_DIR=/tmp/cp-data service/build/coolpilotd &
window/build/coolpilot-window --socket /tmp/cp.sock
```

### Other tools that manage the same settings

`asusctl` (`asusd`), TLP, auto-cpufreq, TuneD and laptop-mode-tools also change power modes, CPU boost, fan curves or charge limits,
and can silently undo changes made here. The installer and the Dashboard warn when one of them is running. Use one tool for these
settings, for example `sudo systemctl disable --now tlp` (systemd) or `sudo rc-update del tlp && sudo rc-service tlp stop` (OpenRC).

---

## Using it

- **Open it** from the app launcher, or run `coolpilot`. A second start brings the open window to the front (one window at a time).
  `Ctrl+K` searches pages, settings and actions.
- **Stability mode** is a workaround, not a fix: less heat and current means less flexing of the board and its solder joints. Turn it on
  from the Dashboard or configure it on its own page; enable *Turn on at every boot* to keep it.
- **On battery** the firmware lowers limits (for example GPU Dynamic Boost is locked to 0 W, CPU limits max 65 W instead of 80 W). The
  app fits your values into the current range and shows locked settings as 🔒 instead of failing.
- **Crash tests:** start a test on *Crash diagnostics*, wait about 2 minutes, then press or lift the laptop while clicking the matching
  area on the screen. After a freeze and reboot, open *Crash diagnostics* and *History*: the last log lines and the black box show the
  moment it died.
- The crash-test script also works without the app:

  ```bash
  ~/crashdiag/crashdiag.sh test cpu 15     # idle | cpu | ram | gpu | disk | all
  ~/crashdiag/crashdiag.sh report          # after a crash + reboot
  ```
- **All displays dark after a change?** Wait 15 seconds: it undoes itself. Otherwise run `coolpilot display extend`, also over SSH.

More fixes: [docs/troubleshooting.md](docs/troubleshooting.md).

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

Run it as your own user (it asks the service on its socket; `sudo` is not needed, and `coolpilot open` refuses it).

**Omarchy bar**: add to `bar.layout.right` in `~/.config/omarchy/shell.json`:

```json
{ "id": "coolpilot", "type": "command", "exec": "/usr/local/bin/coolpilot bar", "interval": 5,
  "onClick": "coolpilot open", "onRightClick": "coolpilot stability toggle", "onMiddleClick": "coolpilot mode next" }
```

**Waybar**: the same output works as a custom module:

```json
"custom/coolpilot": { "exec": "coolpilot bar", "return-type": "json", "interval": 5,
  "on-click": "coolpilot open", "on-click-right": "coolpilot stability toggle", "on-click-middle": "coolpilot mode next" }
```

The widget shows the CPU temperature, is highlighted while Stability mode is on, shows ⚠ after an unseen crash, and never wakes a
sleeping NVIDIA GPU. One run costs about 4–5 ms of CPU (it is a small program with no event loop), so a 5-second interval is free.

---

## Update, uninstall and go back

**Update**: pull the new code and run the installer again. Restarting the service alone does **not** pick up new code, because the
service runs the copy in `/opt/coolpilot/libexec`:

```bash
git pull
sudo ./install.sh
```

Coming from the old name (**tuf-control**)? The same installer moves your saved settings from `/etc/tuf-control` to `/etc/coolpilot`
and removes the old services and folders.

**Uninstall**:

```bash
sudo ./uninstall.sh
```

Removes the services, udev rule, `/opt/coolpilot`, the `coolpilot` command and the launcher entry, and asks whether to delete your saved
profiles in `/etc/coolpilot` and the black box history in `/var/lib/coolpilot`. Hardware settings return to firmware defaults on the
next reboot (or use **Dashboard → Reset everything to default** first).

**Coming from the Python and web version?** The installer replaces it (the old Python environment in `/opt/coolpilot` is removed; your
settings, profiles, token and history are kept). The web page at `http://127.0.0.1:8787` is gone: an old launcher or browser web app
that points there stops working, so delete it and use the new `CoolPilot` launcher entry.

**Going back to the Python version** (it is not maintained any more): the last one is the git tag `python-last`.

```bash
git checkout python-last && sudo ./install.sh
```

`ci/downgrade-test.sh` checks that this keeps your settings, token and history.

---

## Security

The service has to run as **root** to write to sysfs, so it is locked down:

- **no network port at all**: it listens on a Unix socket, `/run/coolpilot/socket`;
- it checks **who is calling** (the kernel tells it): only root and the account CoolPilot was installed for may talk to it, anyone else
  gets a 403;
- **it trusts that account**: any program running as you can change settings (only the whitelisted ones), as the window itself can;
- only a **whitelist of settings** can be written, each validated against its type and the firmware's live min/max
  (`service/src/hardware/settings.cpp`, `sysfs.cpp`); nothing accepts raw file paths;
- files in your home are written with **your own** file rights, never as root, so a link planted there can't trick the service;
- the window, the command and Wipe files run as you, never root; the wipe helper refuses to run as root;
- crash tests run as your normal user;
- every push runs all tests with AddressSanitizer and UndefinedBehaviorSanitizer, because a memory mistake in C++ code running as root
  is the biggest risk of this design.

Details: [docs/security.md](docs/security.md).

---

## How it works

```
coolpilot-window   the window, as you              Qt Quick (Controls Basic, Svg), Network, DBus
coolpilot          `coolpilot status|mode|…`       Qt Core only; no argument opens the window
coolpilot bar      for status bars                 Qt Core only, no event loop, 4–5 ms a run
   │  /run/coolpilot/socket, one JSON line each way
   ▼
coolpilotd         the service, as root            Qt Core + Network + SQLite, no GUI libraries
   │
   └─ sysfs · hwmon · nvidia-smi · your desktop session (Hyprland, Sway, GNOME, KDE, X11) · the Docker socket

coolpilot-wipe     the Wipe files helper, as you
```

Everything is plain Linux sysfs, no vendor tools required:

| Setting | Interface |
|---|---|
| Performance mode | `/sys/firmware/acpi/platform_profile` (through `powerprofilesctl` when available) |
| CPU boost / frequency / EPP | `/sys/devices/system/cpu/cpu*/cpufreq/` |
| CPU & GPU power limits | `/sys/class/firmware-attributes/asus-armoury/attributes/` |
| Fan curves | hwmon `asus_custom_fan_curve` (`pwmN_auto_pointM_{temp,pwm}`, `pwmN_enable`) |
| Charge limit | `/sys/class/power_supply/BAT*/charge_control_end_threshold` |
| Keyboard RGB | `/sys/class/leds/asus::kbd_backlight/kbd_rgb_mode` (write-only; replayed on boot/resume) |

Touchpad speed, monitors, workspaces and night light are not sysfs: they live in your desktop session, which the service reaches
through its D-Bus bus or compositor socket as your user. Settings are saved in `/etc/coolpilot/` (`config.json`, `profiles.json`,
`stability.json`); the black box lives in `/var/lib/coolpilot/blackbox.db` (SQLite: raw 2-second readings for 3 days, per-minute history
for a year, and the last 2 minutes before every crash forever).

What it costs, measured on the FA507NVR: the status bar program 0.08–0.10% of one core at a 5-second interval, the window about
70 MB with the Dashboard and under 100 MB after opening every page, 0.3% CPU on the Dashboard and nothing while hidden. See
[docs/architecture.md](docs/architecture.md).

---

## Building and testing

Nothing here needs root or touches hardware: the tests run the programs on a fake machine made of temporary folders.

```bash
(cd service/build && ctest)          # alert rules, display arithmetic, GNOME text reader
(cd wipe/build && ctest)             # the wipe engine
(cd tests && python -m pytest)       # contract tests: the service and the command, on a fake machine (needs pytest)
python3 bar/tests/compare.py bar/build/coolpilot-bar service/build/coolpilotd
python3 window/tests/smoke.py window/build/coolpilot-window                       # offscreen; any QML warning fails
python3 window/tests/e2e.py window/build/coolpilot-window service/build/coolpilotd
window/tests/run-qml.sh              # sliders, fan curve, display drag (QtQuickTest)
python3 window/tests/screenshots.py window/build/coolpilot-window                 # remakes docs/screenshots
shellcheck install.sh uninstall.sh crashdiag/crashdiag.sh ci/*.sh
clang-format -i $(git ls-files '*.cpp' '*.h')   # the format of the C++ code (.clang-format)
ruff check .                         # the Python of the tests (ruff.toml)

# everything on Arch in a container, with the sanitizers on (as CI does)
podman run --rm --tmpfs /tmp:exec -e SANITIZE=1 -v "$PWD:/src:ro" docker.io/library/archlinux:latest bash /src/ci/build-test.sh
```

**Never run the install tests in a `--privileged` container on a real laptop without `-v /sys:/sys:ro`**: a container shares the host's
`/sys`, and the boot step writes fan settings. [docs/development.md](docs/development.md) has the details, the fake machine, the
environment variables and CI.

---

## Project structure

```
service/                 coolpilotd: the root service (C++, Qt Core + Network + SQLite): socket, hardware, black box, alerts, displays, Docker
window/                  coolpilot-window: the Qt Quick window (all 21 pages); src/qml/ has the pages; icons/
cli/                     coolpilot-cli: the `coolpilot` command
bar/                     coolpilot-bar: `coolpilot bar` for status bars (a few ms per run)
common/                  the words `coolpilot status` and `coolpilot bar` share
wipe/                    coolpilot-wipe: the helper of the Wipe files page
tests/contract/          the tests of the service and the command, on a fake machine
crashdiag/               stand-alone crash-test script
systemd/  openrc/        services and udev rules for each init system
ci/                      C++ build and tests, install tests on several distros, the downgrade test
docs/                    documentation
install.sh  uninstall.sh
```

**Where to look:** to change a page, start from `<Name>Page.qml` in `window/src/qml/` (the page list is in `Main.qml`). To follow a
call, find its URL in `service/src/api.cpp` (`docker/docker.cpp` for Docker, `window/src/tools/` for Vibe, Omo Agent and Wipe files), which names
the function that does the work.
[Development](docs/development.md#project-layout) lists the files one by one.

### Naming rules

| What | Rule | Example |
|---|---|---|
| C++ files | lowercase, one word or joined, named after the feature | `chargelimit.cpp`, `displaylayout.cpp` |
| Classes | `PascalCase` | `Poller`, `Client` |
| Pages | `<Name>Page.qml` | `FansPage.qml` |
| Parts and helpers of the window | `PascalCase.qml`, shared arithmetic `PascalCase.js` | `FanCurve.qml`, `Format.js` |
| Contract tests | `test_<feature>.py` | `test_charge_limit.py` |
| API URLs | `/api/<area>/…`, words joined with `-` | `/api/wipe-files/trash` |

- Code used by one page stays next to it. It becomes its own `.qml` or `.js` file when a second page needs it.
- **Never rename** API URLs, page ids (`fans`), `COOLPILOT_*` environment variables, keys in the saved JSON files or database columns:
  installed copies and backups depend on them. This is why Omo Agent still uses its old name in `/api/omega-agent` and the page id
  `omega-agent`.

---

## More documentation

- [Architecture](docs/architecture.md): the programs, the socket, what it costs, the decisions
- [Development](docs/development.md): how it works, project layout, tests, environment variables and CI
- [Security](docs/security.md) · [Hardware](docs/hardware.md) · [State and data](docs/state.md) · [Gotchas](docs/gotchas.md)
- [Pages](docs/pages.md) · [Terminal command](docs/cli.md) · [Conventions](docs/conventions.md)
- [Troubleshooting](docs/troubleshooting.md): fixes for common problems
- [Dual boot with Windows](docs/windows.md): the same Stability settings in G-Helper

---

## License

[MIT](LICENSE.md)
