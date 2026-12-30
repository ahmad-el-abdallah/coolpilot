# CoolPilot — AI assistant quick reference

Local control panel for Linux laptops: **C++20 + Qt 6** (a root service, a Qt Quick window, a command, a status-bar program, a wipe helper, a file recovery helper).
Reads/writes kernel sysfs, manages power modes, CPU/GPU limits, fan curves, battery charge limits, keyboard RGB,
monitor arrangement, workspaces, night light, and alerts. No Python, no web server, no browser version.

Born on an ASUS TUF A15 (FA507NVR) with intermittent freezes → ships **Stability mode**.

> ⚠️ **Do NOT run `sudo ./install.sh` on this laptop until the user says so.** It rebuilds everything and replaces the
> running root service, which controls this laptop's hardware (the C++ version has been installed since 2026-12-27; the last Python version
> is the git tag `python-last`). Test installs in a podman container (`ci/`), with `/sys` read-only (`-v /sys:/sys:ro`); never a privileged
> one that runs `import` or the boot unit, it shares the host's `/sys`. Phase 4 (deleting `backend/` and `frontend/`) was done on 2026-12-27
> at the user's request, skipping the day-long comparison and the two weeks of use.

---

## Quick commands

```bash
# Build (each program has its own folder; build/ is git-ignored)
for d in service cli bar wipe recover; do cmake -S $d -B $d/build -DCMAKE_BUILD_TYPE=Release && cmake --build $d/build -j"$(nproc)"; done
cmake -S window -B window/build -DCMAKE_BUILD_TYPE=Release && cmake --build window/build -j"$(nproc)"

# Tests
(cd service/build && ctest)            # alert rules, display arithmetic, GNOME text reader
(cd wipe/build && ctest)               # tests use temp files and a tiny tmpfs in a private namespace
(cd recover/build && ctest)            # small images and a stand-in UDisks2; wipe/ and recover/tests/disk-proof: real filesystems in a VM
(cd tests && uv run --no-project --with pytest pytest)   # contract tests: service + command on a fake machine (needs the builds above)
python3 bar/tests/compare.py bar/build/coolpilot-bar service/build/coolpilotd
python3 window/tests/smoke.py window/build/coolpilot-window && python3 window/tests/e2e.py window/build/coolpilot-window service/build/coolpilotd && window/tests/run-qml.sh

# Everything on Arch in a container, as CI does (SANITIZE=1: ASan + UBSan on every program; rootless podman works, needs network)
podman run --rm --tmpfs /tmp:exec --device /dev/fuse --cap-add SYS_ADMIN -e SANITIZE=1 -v "$PWD:/src:ro" docker.io/library/archlinux:latest bash /src/ci/build-test.sh

# Try the service by hand as a normal user (reads work, writes fail), and the window on it
COOLPILOT_SOCKET=/tmp/cp.sock COOLPILOT_CONFIG_DIR=/tmp/cp-conf service/build/coolpilotd &
window/build/coolpilot-window --socket /tmp/cp.sock

# Install / update (SEE THE WARNING ABOVE)
sudo ./install.sh        # ./install.sh --check only looks, no root

# Format and lint
clang-format -i $(git ls-files '*.cpp' '*.h')      # .clang-format; QML and JS by hand
ruff check .                                        # the Python of the tests
shellcheck install.sh uninstall.sh ci/*.sh
```

---

## Architecture (see `docs/architecture.md`)

| Program | Stack | Notes |
|---|---|---|
| `coolpilotd` (`service/`) | Qt Core + Network | Runs as **root** for sysfs writes. Unix socket `/run/coolpilot/socket`, JSON lines, one connection per request. `--apply [--reapply]` is what the boot/resume units run |
| `coolpilot-window` (`window/`) | Qt Quick (Controls Basic), Svg, DBus | Runs as the user. All 19 pages. Answers Vibe, Omo Agent, Wipe & recover and Virtual machines itself (`window/src/tools/`) |
| `coolpilot-cli` (`cli/`) | Qt Core | `coolpilot ...`; no argument opens the window |
| `coolpilot-bar` (`bar/`) | Qt Core, plain `AF_UNIX` | `coolpilot bar` every few seconds, 4–5 ms |
| `coolpilot-wipe` (`wipe/`) | Qt Core + DBus | Wipes files, runs as the user, never root |
| `coolpilot-recover` (`recover/`) | Qt Core + DBus, libtsk, FUSE; starts PhotoRec, ddrescue | Finds deleted files; only ever reads the drive; runs as the user, never root |
| Init | systemd + OpenRC (dual) | Installer auto-detects and installs the right one |

All installed into `/opt/coolpilot/libexec/` (one folder: the cli finds the window beside itself, the window finds its two helpers).
`/usr/local/bin/coolpilot` is a small `sh` wrapper. Qt 6.4 is the minimum (Debian 12, Ubuntu 24.04): don't use newer API (`QTimeZone::UTC` is 6.5).

---

## Security model (see `docs/security.md`)

- No TCP port. The socket is mode 0777; the **caller's uid** (`SO_PEERCRED`) must be root or `COOLPILOT_USER` (the units set it: under systemd there is no `SUDO_USER`).
- Sysfs writes whitelist-only (`service/src/hardware/settings.cpp`, `sysfs.cpp`), each validated against current firmware min/max.
- Files in the user's home are written with the user's own rights (`service/src/desktop/userfiles.*`), never as root.
- `/etc/coolpilot/token` is no longer used (kept for going back to the Python version).

---

## File layout

```
service/src/    main.cpp, server.*, api.* (routes), system.*, processes.*, then one header and one .cpp per module in
                base/ (config, tools, pyformat, ...) hardware/ (sysfs, settings, sensors, gpu, fans, keyboard) tuning/ (profiles, fanmode, stability,
                chargelimit, backup) desktop/ (session, userfiles, alerts, watcher (their rules), workspaces, pointer, nightlight, gpumode)
                displays/ (monitors + one file per desktop) docker/. Included as "hardware/sysfs.h"
service/tests/  ctest (watcher, layout, gvariant), golden/ (frozen from the Python version)
window/src/     client.* (the socket), poller.*, dashboard.*, theme.*, instance.* (one window), tools/ (vibe, omo, wipe, recover, vms, vmcreate, vbox, helperprocess), qml/ (pages)
window/tests/   smoke.py, e2e.py, run-qml.sh, fixtures/
tests/contract/ pytest harness + fake machine (faketree.py, fakeengine.py): the spec of the service and the command
common/         statustext.* (cli and bar), inhibitor.* and wipetag.h (wipe and recover)
bar/ cli/ wipe/ recover/ systemd/ (3 units + udev) openrc/ (3 scripts + udev + sleep hook) ci/ docs/ install.sh uninstall.sh
```

Every file is listed in `docs/development.md`; naming rules are in `README.md`. Never rename API URLs, page ids,
`COOLPILOT_*` variables or saved JSON keys (Omo Agent stays `/api/omega-agent` and page id `omega-agent`).

---

## Hardware layer — sysfs mappings (see `docs/hardware.md`)

| Setting | sysfs path |
|---|---|
| Perf mode | `/sys/firmware/acpi/platform_profile` (falls back to `powerprofilesctl`) |
| CPU boost/freq/EPP | `/sys/devices/system/cpu/cpu*/cpufreq/` |
| CPU/GPU power limits | `/sys/class/firmware-attributes/asus-armoury/attributes/` |
| Fan curves | hwmon `pwmN_auto_pointM_{temp,pwm}`, `pwmN_enable` |
| Charge limit | `/sys/class/power_supply/BAT*/charge_control_end_threshold` |
| Keyboard RGB | `/sys/class/leds/asus::kbd_backlight/kbd_rgb_mode` (write-only) |

Touchpad/mouse sensitivity, monitor arrangement, workspaces and night light are NOT sysfs — they reach into the user's desktop session via D-Bus / compositor socket (`service/src/desktop/session.cpp`). Processes are read from `/proc`.

---

## State & data (see `docs/state.md`)

| Path | Contents |
|---|---|
| `/etc/coolpilot/config.json` | Current settings |
| `/etc/coolpilot/profiles.json` | Saved profiles |
| `/etc/coolpilot/stability.json` | Stability mode config |

---

## Critical gotchas (see `docs/gotchas.md`)

1. **Firmware reload on mode change** → udev rule re-applies settings
2. **Fan mode persistence** → stored in config.json, re-applied at boot/resume/profile-change
3. **Keyboard RGB is write-only** → remembered and replayed
4. **Hyprsunset config only at startup** → any change restarts daemon
5. **Hyprland monitor `disabled` field required** → `mode="disable"` rejected
6. **Hyprland workspace dispatch uses Lua expressions**
7. **Battery-on limits** → GPU Dynamic Boost = 0W, shows 🔒 instead of failing
8. **GPU readings** → `nvidia-smi` would wake a sleeping card, so it is only asked while the card is awake
9. **Conflicting tools** (asusctl/asusd, TLP, auto-cpufreq, TuneD, laptop-mode-tools) silently undo changes
10. **Files in the user's home** → write them with `userfiles.*`, or they end up owned by root
11. **Window**: nothing polls while it can't be seen; the graphics variables that keep it off the NVIDIA GPU must not reach programs it starts
12. **Display positions count scaled pixels** → 1920 at 125% is 1536 wide; anything else leaves a hole the mouse can't cross
13. **Alpine 3.20**: `coolpilot-wipe` doesn't build (musl headers lack `STATX_MNT_ID`); the installer leaves it out
14. **Recovering never writes to the drive it reads**: it is opened read-only through UDisks2, and `recover/` must not get a way to open it otherwise
15. **VirtualBox's window can crash and takes the machine with it** → machines start as `separate` (window and machine are two processes). It also puts a window's old size back 0.4 s after a change (`fitWindow` in `vms.cpp`)

---

## Conventions (see `docs/conventions.md`)

- C++20 (the wipe helper: C++17), Qt 6.4 API only, `-Wall -Wextra` with no warnings; the service links Qt Core + Network only.
- Before writing a helper, look for it: `tools::` runs programs, `session::` runs them as the desktop user, `userFiles::` writes in their home,
  `markedBlock::` edits a user's config file, `json::` / `py::` (values and the exact error words), `Failure` refuses, `config::` holds saved settings;
  in the window `Format.js`, `Words.qml` / `Paragraph.qml`, `Poller`.
- One header and one .cpp per module. File-local code goes in the file's one anonymous namespace; includes: own header, project, Qt, system.
- Names: `PascalCase` types, `camelCase` functions, `m_` private members, `CAPITALS` constants.
- Comments say why, or warn. Not what the next line does, not where code came from.
- Contract tests are the spec: a test is never edited so the service passes it. Golden files are frozen (the Python version is gone).
- Window: only the open page is loaded; every timer tied to visibility; no private Qt API; no endless animation.
- Two init systems: installer detects and installs systemd OR OpenRC (never both).
- Python is only the test harness (`tests/`, `bar/tests`, `window/tests`, `ci/`); nothing of the product is Python.

---

## CLI (`coolpilot` command, installed to `/usr/local/bin`) (see `docs/cli.md`)

```
coolpilot                             # open the CoolPilot window
coolpilot status                      # live sensor summary
coolpilot stability on|off|toggle
coolpilot mode silent|balanced|turbo|next
coolpilot fans default|stability|performance
coolpilot profile [name]              # list or apply
coolpilot gaming                       # max performance
coolpilot charge full|cancel|NN        # charge to 100% once, or set limit
coolpilot display extend|duplicate|internal|external
coolpilot alerts [on|off|test]
coolpilot export [file]               # dump all settings
coolpilot import <file>
coolpilot bar                         # JSON for status bars (waybar, Omarchy bar)
coolpilot open                        # open the window
```

---

## Pages (19) (see `docs/pages.md`)

Dashboard · Stability · Power & CPU · Fans · GPU · Battery & Display · Input & Keyboard
Displays · Workspaces · Night Light · **Processes** · Alerts · Profiles · System
**Docker** · **Set up Vibe** · **Omo Agent** · **Wipe & recover** (page id `wipe`) · **Virtual machines** (page id `vms`)

`Ctrl+K` opens search over every page, setting and action.

---

## Further reading

`docs/architecture.md` (programs, socket, costs, decisions) · `hardware.md` · `security.md` · `state.md` · `gotchas.md` · `conventions.md` · `cli.md` ·
`pages.md` · `development.md` (build, tests, env variables, CI, file list) · `troubleshooting.md` · `windows.md` ·
`file-recovery-plan.md` (recovering deleted files: phase 1 is built, what was found out, the next phases).
