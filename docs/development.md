# Development

> ⚠️ **After any code changes**: Run `sudo ./install.sh` to rebuild and reinstall.
> - Backend changes: installs updated Python code to `/opt/coolpilot/backend/`
> - Frontend changes: runs `npm run build` (needs Node 20.19+/22.12+) and copies `dist/` to `/opt/coolpilot/frontend/dist/`
> - Restarts the `coolpilot` service

```bash
# backend tests (use a fake sysfs tree - safe to run anywhere)
cd backend && uv run pytest          # or: python -m venv .venv && pip install flask waitress pytest

# frontend type-check and build (commit frontend/dist too - it's the prebuilt UI)
cd frontend && npm install && npm run lint && npm run build

# run the UI with hot reload against a running backend
cd frontend && VITE_COOLPILOT_TOKEN=$(sudo cat /etc/coolpilot/token) npm run dev
```

Running the backend as a normal user works for reading (writes fail with "permission denied"):

```bash
cd backend && COOLPILOT_PORT=8788 COOLPILOT_CONFIG_DIR=/tmp/coolpilot-conf uv run python -m coolpilot
```

**Demo server** — the whole app with example data (a month of history, crashes, alerts), no hardware
needed and nothing read from or written to your machine. Used for the screenshots above:

```bash
cd frontend && npm run build && cd ../backend && uv run python tests/demo_server.py   # http://127.0.0.1:8790
```

**Continuous integration** — every push runs the backend tests on Python 3.9–3.14, type-checks and
builds the UI (and checks the committed `frontend/dist` matches), runs shellcheck, and installs,
uses and uninstalls CoolPilot in systemd containers of Ubuntu, Debian, Fedora, openSUSE and Arch,
and in an Alpine/OpenRC container (`ci/distro-test.sh`, run against both `ci/Dockerfile` and
`ci/Dockerfile.openrc`). The optional Wipe files helper (`wipe/`) is built and tested on **one** distro only,
Arch (`ci/wipe-test.sh`, job `wipe-helper`): ctest plus the helper-backed pytest file, as a normal user in a
`--privileged --tmpfs /tmp:exec` container (Docker mounts tmpfs noexec, and the tests run from it) (the free-space tests need an unprivileged user namespace). It can be run locally
with `podman run --rm --privileged --tmpfs /tmp:exec -v "$PWD:/src:ro" docker.io/library/archlinux:latest bash /src/ci/wipe-test.sh`.

## How it works

Everything is plain Linux sysfs — no vendor tools required:

| Setting | Interface |
|---|---|
| Performance mode | `/sys/firmware/acpi/platform_profile` (via `powerprofilesctl` when available) |
| CPU boost / frequency / EPP | `/sys/devices/system/cpu/cpu*/cpufreq/` (amd-pstate, acpi-cpufreq or intel_pstate) |
| CPU & GPU power limits | `/sys/class/firmware-attributes/asus-armoury/attributes/` |
| Fan curves | hwmon `asus_custom_fan_curve` (`pwmN_auto_pointM_{temp,pwm}`, `pwmN_enable`) |
| Charge limit | `/sys/class/power_supply/BAT*/charge_control_end_threshold` |
| Keyboard RGB | `/sys/class/leds/asus::kbd_backlight/kbd_rgb_mode` (write-only; CoolPilot remembers the last value and replays it on boot/resume) |

The firmware reloads its own fan curves and power limits whenever the performance mode changes -
wiping out CoolPilot's fan mode / Stability settings - so `coolpilot-resume` also runs on every
such change, not just sleep and AC plug/unplug: the `platform-profile` class device emits a udev
`change` event on every write, including from the Fn+F5 hotkey or another tool, so the systemd and
OpenRC udev rules both match `SUBSYSTEM=="platform-profile"` too (`systemd/90-coolpilot.rules`,
`openrc/90-coolpilot.rules`). Harmless to trigger from CoolPilot's own profile changes too (which
already re-apply synchronously) - the kernel only emits the event when the value actually changes,
so a same-value re-apply doesn't loop.

The one exception: touchpad/mouse sensitivity isn't sysfs at all — it's owned by whichever desktop
session is logged in, so `coolpilot/desktop.py` reaches into that user's own D-Bus bus / compositor
socket (the same way `alerts.py` delivers a desktop notification) to read and set it. See
`coolpilot/hw/pointer.py`.

Monitor arrangement (`coolpilot/hw/monitors.py`) and the workspace switcher (`coolpilot/hw/workspaces.py`)
reach into the session the same way, Hyprland only (no Sway/GNOME/KDE/X11 branch, unlike pointer.py).
Monitors persist into `~/.config/hypr/monitors.lua` (`hl.monitor({...})` calls - the same native-Lua
mechanism `input.lua` already uses) with the same backup/reload/rollback safety net as
`pointer.set_hypr_input_lua()`; workspace switching is pure live `hyprctl dispatch` with nothing to
persist. Two things learned the hard way, from testing against a real session rather than the
wiki: this Hyprland build's `dispatch` CLI takes a Lua expression (`hl.dsp.focus({workspace="3"})`,
`hl.dsp.window.move({workspace="3", follow=false, window="address:0x..."})`), not the classic
comma-separated form; and a monitor's enabled state needs an explicit `disabled = true`/`false` field
every time (`mode = "disable"`, the classic `.conf` syntax, is rejected, and Hyprland remembers the
disabled state across calls that don't mention the field at all).

Night Light (`coolpilot/hw/nightlight.py`) drives Hyprland's `hyprsunset` daemon, a separate
process from Hyprland itself with its own plain config format: `~/.config/hypr/hyprsunset.conf`
holds one or more `profile { time = HH:MM; identity = true | temperature = N }` blocks, and
`hyprctl hyprsunset <request>` is a live IPC path (`temperature <N>` sets it, bare `temperature`
queries it, `identity` turns the filter off) that never touches that file. Unlike monitors.lua,
hyprsunset has no reload command - the file is only read at process startup - so CoolPilot is the
only source of truth for mode/schedule (hyprsunset can't report either back, same situation as
`keyboard_rgb.py`), replayed by `nightlight.enforce()` at boot/resume. It isn't started by default:
CoolPilot launches it detached (`setsid uwsm-app -- hyprsunset`, the same way Omarchy's own
`omarchy-toggle-nightlight` does) when needed, and resends a temperature until it actually sticks
(a freshly-started daemon briefly re-applies its own config-file default and can silently override
a value set right after starting it - this race is documented in Omarchy's own script). The daemon
is killed and restarted whenever the config file's content actually changes *and* it's already
running - not just on a schedule change: confirmed live that a daemon started with one profile, with
its file then edited in place to a different value with no restart, applies the stale in-memory
value at the next scheduled time regardless of what's now on disk (a profile at `22:09` kept showing
the original `3500` after the file was rewritten to `2200` without a restart). So even a plain
permanent-mode temperature tweak needs a restart once something is already running, since the old
`00:00` profile would otherwise re-fire at the next midnight. Off pushes `identity` for an immediate
effect and then stops the daemon outright, rather than leaving it running with stale profiles that
could silently re-assert a tint later.

`enforce()` can't be the whole story for surviving a reboot: it runs as root at boot/resume, before
a desktop session necessarily exists, so it has nothing to reach when nobody's logged in yet. The
real fix is `o.launch_on_start("hyprsunset")`, added to `~/.config/hypr/autostart.lua` whenever mode
isn't "off" (removed again when it is) - the documented Hyprland autostart hook (confirmed against
`helpers.lua`'s own `o.launch_on_start` implementation), so hyprsunset launches itself and loads the
already-persisted config fresh on every later Hyprland start, with no CoolPilot service involved.
Also confirmed live: hyprsunset loads *every* `profile{}` block in the file, not just CoolPilot's -
Omarchy's own shipped default block kept competing with CoolPilot's schedule at its own time
otherwise - so any profile block outside CoolPilot's marked region gets commented out (backed up
first) whenever mode isn't "off".

Crash/boot history (`diag.crash_history()`) normally comes from `journalctl`. On a system with no
systemd-journald (OpenRC: Alpine, Gentoo, Artix, Devuan...) it falls back to the black box's own
data instead (`blackbox.boots_from_samples()`): a boot with no "clean shutdown" marker - written by
a SIGTERM handler every init system triggers before a real shutdown/reboot, see
`blackbox.install_shutdown_handler()` - is treated as a crash.

Saved state lives in `/etc/coolpilot/` (`config.json`, `profiles.json`, `stability.json`, `token`).
Black-box recordings and history live in `/var/lib/coolpilot/blackbox.db` (SQLite, every reading
committed with `synchronous=FULL`): raw 2-second readings for 3 days, per-minute history for a year,
and the last 2 minutes before every crash forever — a few MB in total.

## Project layout

```
backend/            Flask API (Python)
  coolpilot/app.py          routes + serving the built UI
  coolpilot/security.py     host check + token
  coolpilot/hw/             sysfs settings whitelist, sensors, fans, GPU, keyboard RGB
  coolpilot/desktop.py      reach into a logged-in user's session (D-Bus, compositor) from root
  coolpilot/hw/pointer.py   touchpad/mouse sensitivity per desktop (Hyprland, Sway, GNOME, KDE, X11)
  coolpilot/hw/monitors.py   Hyprland monitor arrangement (position/resolution/primary/mirror) -> monitors.lua
  coolpilot/hw/workspaces.py Hyprland workspace switch/move windows, live only, nothing persisted
  coolpilot/hw/nightlight.py Hyprland night light (blue-light filter) via hyprsunset -> hyprsunset.conf, Off/Permanent/Schedule
  coolpilot/profiles.py     profiles, apply order, boot / resume re-apply, factory reset
  coolpilot/stability.py    configurable Stability mode
  coolpilot/fanmode.py      Default / Stability / Custom fan mode that sticks
  coolpilot/diag.py         crash tests + crash history
  coolpilot/blackbox.py     always-on recorder, history store, crash capture
  coolpilot/report.py       repair report
  coolpilot/alerts.py       desktop alerts (checks + delivery to each user's desktop)
  coolpilot/backup.py       settings export / import
  tests/              pytest suite against a fake sysfs tree, plus demo_server.py
frontend/           React + TypeScript + Vite UI
crashdiag/          standalone crash-test script
systemd/            service units + udev rule (systemd distros)
openrc/             init scripts + udev rule + elogind sleep hook (OpenRC distros)
ci/                 wipe-test.sh builds and tests the wipe helper on Arch; install test on Ubuntu, Debian, Fedora, openSUSE, Arch and Alpine/OpenRC (GitHub Actions)
install.sh / uninstall.sh   detect systemd vs OpenRC and install the matching one
```
