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
needed and nothing read from or written to your machine. Used for the screenshots in the README:

```bash
cd frontend && npm run build && cd ../backend && uv run python tests/demo_server.py   # http://127.0.0.1:8790
```

**The window** — run it on its own against any running server, such as the demo:

```bash
/usr/bin/python3 -I backend/coolpilot/app_window.py http://127.0.0.1:8790/   # --check: can this system show it?
```

**Contract tests** (`backend/contract/`) — the same API checks as `backend/tests/`, but against a **running service** in its own
process, so they also hold for the C++ service that replaces it (rewrite phase 2). They see the service only through HTTP, the files
it saves and the fake machine around it: no `import coolpilot` (a test enforces this), no monkeypatching.

```bash
cd backend && uv run pytest contract                       # starts `python -m coolpilot` once per test file, on a free port
COOLPILOT_CONTRACT_CMD="/path/to/coolpilot-service" COOLPILOT_CONTRACT_APPLY_CMD="/path/to/coolpilot-service --apply" \
    uv run pytest contract                                 # any other program that follows the same rules (the apply one gets --reapply too)
```

- **The fake machine** (`contract/faketree.py`) is made of temporary folders: a sysfs tree, the config, data and diagnostics folders, an empty
  `/run/user`, and a `bin` folder that is the service's **whole `PATH`**. A fake program is a script in `bin` (`fake_tool(name, answer)`) that logs
  its arguments and prints what the test told it to; the test reads the log (`tool_calls(name)`).
- **A fake desktop session** (`faketree.add_session()`): a logged-in user (the test's own, since the service isn't root there) with a session bus, and
  with `hypr=True` a running Hyprland. Its programs (`hyprctl`, `swaymsg`, `gsettings`, `xinput`, `pgrep`...) are `fake_script(name, shell)` scripts that log
  their arguments (`tool_calls(name)`). The service's environment is built from nothing (`test_session_isolation.py` checks that no desktop variable gets in),
  and `COOLPILOT_SESSION_HOME` keeps every file the service writes for the user inside a temporary folder.
- **A fake Hyprland that keeps its state** (`faketree.fake_hyprland()`): a laptop screen and an external one; `hyprctl` answers from a file and `reload` re-reads `monitors.lua` (or the older `hyprland.conf`) like the real one, with its quirks. `hypr_plug(name, plugged)` unplugs and replugs a monitor, `hypr_read()` / `hypr_write()` look at and change the state. The Displays tests use short waits (`SERVICE_ENV`), and `test_monitors_plug.py` a 0.2 s watcher.
- **Fake Sway, KDE, X11 and GNOME** (`fake_sway()`, `fake_kde()`, `fake_x11()`, `fake_gnome()`): the same idea, with `swaymsg`, `kscreen-doctor`, `xrandr` and `gdbus` keeping their outputs in a file (`fake_state_read(name)` / `fake_state_write(name, state)`), `fake_process(comm, env)` for the programs the service looks for in the fake `/proc` (`plasmashell`, a program with `DISPLAY`), and `add_session` making real socket files.
- **Fake Docker Engine** (`fakeengine.py`, started by `fake_engine(containers=[...], images=[...], networks=[...], volumes=[...], stats={id: ...}, df={...})`): the Engine's HTTP API on the
  socket `DOCKER_HOST` names, standard library only, its state one JSON file (`engine_read()` / `engine_write()`), every request logged (`engine_requests()`), maps written sorted as Go does,
  every answer closes the connection. `stall={"/containers/json": 3}` makes it wait before answering a path. `engine_container()`, `engine_image()`, `engine_network()` and `engine_volume()` build
  what `docker inspect` shows. **Python needs the `docker` package for these tests** (it is in the dev dependencies, and CI's contract job installs it): without it the service takes its `docker` command
  path, which the installed program never does (`install.sh` installs the SDK). The C++ service speaks the Engine's HTTP API itself (`engine.*`) and never runs `docker`.
- **TCP only:** the token and Host tests (`test_security_tcp.py`). The caller check of the socket has its own file (`test_security_socket.py`).
- **A test file can change the service's environment** with `SERVICE_ENV = {...}` (the recorder and alert tests use a 0.1 s interval).
- **Left out on purpose:** Vibe, Omo Agent, Wipe files and the user's files (phase 3 moves them into the window, the C++ service won't serve
  them); everything that needs a desktop session: done in phase 2e, with a fake
  compositor; what Docker answers (containers, logs, exec, limits): phase 2f, with a fake Engine on a socket (below; reading is done, the rest follows). (Crashed sessions and history
  over time are covered since 2d, the 24-hour timeout of "charge to 100% once" since 2c, both as contract tests.)

**The C++ service** (`service/`, phase 2 of the rewrite) is what `install.sh` installs on this branch (phase 3e): it builds `coolpilotd`, `coolpilot-cli`, `coolpilot-bar`, `coolpilot-window` and `coolpilot-wipe` in a temporary folder, and only when all of them built does it stop the old service and copy them to `/opt/coolpilot/libexec/` (one folder: the command finds the window beside itself, the window finds the wipe helper there). It links the system SQLite (the black box history): `sqlite` on Arch, `libsqlite3-dev` on Debian and Ubuntu, `sqlite-devel` on Fedora and openSUSE. `--no-window` leaves out the window. **Running it on a laptop switches the hardware from the Python service to the C++ one**; the last Python version is the git tag `python-last`.

```bash
cmake -S service -B service/build && cmake --build service/build          # Qt 6.4+ (Core, Network, Test for ctest) and sqlite3
(cd service/build && ctest)                                              # the alert rules (tests/watcher_test.cpp), the display arithmetic (tests/layout_test.cpp) and GNOME's text reader (tests/gvariant_test.cpp)
cmake -S cli -B cli/build && cmake --build cli/build   # the command contract/test_cli_command.py runs
cd backend && B=$PWD/../service/build/coolpilotd COOLPILOT_CONTRACT_CLI_CMD=$PWD/../cli/build/coolpilot-cli COOLPILOT_CONTRACT_TOOLS_CMD=$PWD/../window/build/coolpilot-tools COOLPILOT_CONTRACT_SOCKET=1 COOLPILOT_CONTRACT_CMD=$B COOLPILOT_CONTRACT_APPLY_CMD="$B --apply" uv run pytest contract
```

With `COOLPILOT_CONTRACT_SOCKET=1` the suite talks to the service over its Unix socket (one JSON line each way, see the plan) and runs only the
tests listed in `contract/socket_allowlist.txt` (a whole file, or `file::test`); the list grows with each phase, and a test is never edited so the
C++ service passes it. The token and Host tests (`test_security_tcp.py`) are skipped there and `test_security_socket.py` runs instead.
`COOLPILOT_CONTRACT_CLI_CMD` is the `coolpilot` command `contract/test_cli_command.py` runs as a program (default: `python -m coolpilot.cli`; for the C++ service `cli/build/coolpilot-cli`, which asks on `COOLPILOT_SOCKET` where the Python command asks `COOLPILOT_PORT`). `COOLPILOT_CONTRACT_TOOLS_CMD` is `window/build/coolpilot-tools --socket PATH`: Set up Vibe, Omo Agent and Wipe files act as the desktop user, so the window answers them itself (`window/src/tools/`, library `usertools`) and the service does not; tests that set `USES_TOOLS = True` talk to that program instead of `coolpilotd`. `COOLPILOT_WIPE_HELPER` points at the wipe helper and `COOLPILOT_WIPE_HOME` (tests only) is the home it runs in. `COOLPILOT_CONTRACT_APPLY_CMD` is the program the boot and resume units run (`coolpilotd --apply`; it gets `--reapply` added after sleep or a charger change): it puts the saved choices back and exits, and must not start listening, or it would delete the running service's socket. `contract/test_shapes.py` compares the shape of the main answers with `contract/golden/*.json`; make them again from the Python service with

The window is one window at a time (`window/src/instance.*`: a per-user `QLocalServer`, name `coolpilot-window-<uid>`, `COOLPILOT_WINDOW_INSTANCE` in tests; a second start sends `show <page>` and exits 0, and the first asks Hyprland or Sway to focus it). The numbers of "Identify" are drawn by the window (`window/src/qml/IdentifySigns.qml`, tested by `tests/qml/tst_identify.qml`); the service answers `/api/monitors/identify` with an error.
`COOLPILOT_CONTRACT_WRITE_GOLDEN=1 uv run pytest contract/test_shapes.py`. To try the service by hand as a normal user:
`COOLPILOT_SOCKET=/tmp/cp.sock COOLPILOT_CONFIG_DIR=/tmp/cp-conf COOLPILOT_DATA_DIR=/tmp/cp-data service/build/coolpilotd` (without the data folder it would open `/var/lib/coolpilot/blackbox.db`)..

**Environment variables of the service** (all optional; the contract tests set the ones marked *)

| Variable | Default | What it does |
|---|---|---|
| `COOLPILOT_PORT` * | `8787` | port on 127.0.0.1 (Python service) |
| `COOLPILOT_SOCKET` * | `/run/coolpilot/socket` | the Unix socket (C++ service) |
| `COOLPILOT_TOKEN` * | read from `/etc/coolpilot/token` | the API token (Python service; the C++ one checks the caller instead) |
| `COOLPILOT_EXTRA_HOSTS` | none | more Host names to accept |
| `COOLPILOT_SYSFS_ROOT` * | `/` | where `/sys` and `/proc` are read from and written to |
| `COOLPILOT_CONFIG_DIR` * | `/etc/coolpilot` | `config.json`, `profiles.json`, `stability.json`, token |
| `COOLPILOT_DATA_DIR` * | `/var/lib/coolpilot` | `blackbox.db` |
| `COOLPILOT_DIAG_DIR` * | `~/crashdiag` of the desktop user | the crash-test script and its logs |
| `COOLPILOT_RUN_USER` * | `/run/user` | where logged-in users' sessions are looked for |
| `COOLPILOT_DIST` * | `frontend/dist` | the built UI the service serves |
| `COOLPILOT_BLACKBOX_INTERVAL` * | `2` | seconds between recorder readings |
| `COOLPILOT_CHARGE_CHECK_INTERVAL` * | `30` | seconds between looks at the battery for "charge once" |
| `COOLPILOT_OMARCHY_SHELL` * | `/usr/share/omarchy/shell` | the folder that says this is Omarchy (a low battery alert then borrows the app name that gets past quiet mode) |
| `COOLPILOT_ALERT_RETRY_SECONDS` * | `60` | how often alerts nobody could see are shown again |
| `COOLPILOT_DISPLAY_CONFIRM_SECONDS` * | `15` | how long a display change waits to be kept before it is undone |
| `COOLPILOT_DISPLAY_SETTLE_SECONDS` * | `4` | how long a desktop gets to switch to a new arrangement before it is put back |
| `COOLPILOT_DISPLAY_WATCH_INTERVAL` * | `3` | seconds between looks for a monitor plugged in or out (the contract suite sets 3600 so nothing changes under a test) |
| `COOLPILOT_SESSION_HOME` * | the user's own home | the home folder of every desktop session user: where `~/.config/hypr/input.lua`, `hyprsunset.conf` and the like are read and written. Tests set it so nothing reaches the real home |
| `COOLPILOT_X11_CONF` | `/etc/X11/xorg.conf.d/91-coolpilot-pointer.conf` | where the X11 pointer speed is saved (tests) |
| `COOLPILOT_USER` | `$SUDO_USER`, else the user running it | the desktop user the service works for; the C++ service answers only this user and root |
| `COOLPILOT_NVCC`, `COOLPILOT_OMEGA_HOME`, `COOLPILOT_VIBE_HOME`, `COOLPILOT_WIPE_HELPER`, `COOLPILOT_WIPE_TRASH_TOPS` | | Omo Agent, Vibe and Wipe files (not part of the contract) |

**Continuous integration** — every push runs the backend tests on Python 3.9–3.14 (and the contract tests on 3.12; the C++ service, built with sanitizers, runs the socket allowlist in the Arch job), type-checks and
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
session is logged in, so `coolpilot/desktop/session.py` reaches into that user's own D-Bus bus / compositor
socket (the same way `monitoring/alerts.py` delivers a desktop notification) to read and set it. See
`coolpilot/desktop/pointer.py`.

Monitor arrangement works on five kinds of desktop: `coolpilot/desktop/monitors.py` does what is the same everywhere (checks,
keep or undo, the arrangement per set of monitors), `display_layout.py` the arithmetic, and `display_backends/` talks to each
desktop. On Hyprland it persists into `~/.config/hypr/monitors.lua` (`hl.monitor({...})` calls - the same native-Lua mechanism
`input.lua` already uses) and is rolled back if Hyprland reports a config error. The traps are in [gotchas](gotchas.md).

The workspace switcher (`coolpilot/desktop/workspaces.py`) is Hyprland only: pure live `hyprctl dispatch` with nothing to
persist. This Hyprland's `dispatch` takes a Lua expression (`hl.dsp.focus({workspace="3"})`,
`hl.dsp.window.move({workspace="3", follow=false, window="address:0x..."})`), not the classic comma-separated form.

**Trying the display code on other desktops** needs no second machine: in a container, `sway` (`WLR_BACKENDS=headless
WLR_HEADLESS_OUTPUTS=2`), `kwin_wayland --virtual --output-count 2`, `mutter --headless --virtual-monitor 1920x1080` (twice) and
`Xorg` with the `dummy` driver all run without a screen. Remove the file capabilities of `sway` and `kwin_wayland` first
(`setcap -r`), or a rootless container refuses to start them.

Night Light (`coolpilot/desktop/night_light.py`) drives Hyprland's `hyprsunset` daemon, a separate
process from Hyprland itself with its own plain config format: `~/.config/hypr/hyprsunset.conf`
holds one or more `profile { time = HH:MM; identity = true | temperature = N }` blocks, and
`hyprctl hyprsunset <request>` is a live IPC path (`temperature <N>` sets it, bare `temperature`
queries it, `identity` turns the filter off) that never touches that file. Unlike monitors.lua,
hyprsunset has no reload command - the file is only read at process startup - so CoolPilot is the
only source of truth for mode/schedule (hyprsunset can't report either back, same situation as
`keyboard_rgb.py`), replayed by `night_light.enforce()` at boot/resume. It isn't started by default:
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

Crash/boot history (`crash_diagnostics.crash_history()`) normally comes from `journalctl`. On a system with no
systemd-journald (OpenRC: Alpine, Gentoo, Artix, Devuan...) it falls back to the black box's own
data instead (`blackbox.boots_from_samples()`): a boot with no "clean shutdown" marker - written by
a SIGTERM handler every init system triggers before a real shutdown/reboot, see
`blackbox.install_shutdown_handler()` - is treated as a crash.

Saved state lives in `/etc/coolpilot/` (`config.json`, `profiles.json`, `stability.json`, `token`).
Black-box recordings and history live in `/var/lib/coolpilot/blackbox.db` (SQLite, every reading
committed with `synchronous=FULL`): raw 2-second readings for 3 days, per-minute history for a year,
and the last 2 minutes before every crash forever — a few MB in total.

## Project layout

The [README](../README.md#project-structure) has the short version and the naming rules.

### Backend (`backend/coolpilot/`)

```
__main__.py              starts the server, the recorder and the charge-limit watcher
app.py                   builds the Flask app: security, one blueprint per area, the built UI, error answers
security.py              Host header check and API token
cli.py                   the `coolpilot` command (stdlib only, talks to the running server)
app_window.py            the CoolPilot window (GTK 3 + WebKitGTK); runs on the system Python as the desktop user
identify_window.py       the big number on each display ("Identify"); same rules as app_window.py
apply_boot.py            run by coolpilot-boot and coolpilot-resume
omo_agent.py             Omo Agent: status, models, opening its installer in the user's terminal
vibe_app.py              Set up Vibe: status, folder check, opening its installer in the user's terminal, removing it
wipe_files.py            Wipe files: starts coolpilot-wipe as the desktop user and talks to it

routes/                  the /api URLs; they read the request, call the modules below and answer in JSON
  json_api.py            the request's JSON, input checks and the error format, shared by every route
  hardware.py            sensors, settings, fan curves, keyboard backlight
  desktop.py             pointer speed, monitors, workspaces, night light, desktop GPU
  tuning.py              profiles, Stability mode, charge to 100% once, backup, factory reset
  monitoring.py          processes, crash tests, black box, history, repair report, alerts
  docker.py  vibe_app.py  omo_agent.py  wipe_files.py
  system.py              model and warranty, and the light status the bar widget and CLI poll

hw/                      the hardware
  sysfs.py               the whitelist of settings: the only things that can be written
  sensors.py             temperatures, clocks, usage, fans, battery
  fans.py                ASUS custom fan curves and the presets
  gpu.py                 NVIDIA status, without waking a sleeping GPU
  keyboard_rgb.py        keyboard color, effect and speed
  device.py              the laptop's name and CPU

desktop/                 the logged-in user's session, reached from the root service
  session.py             finds the session and runs commands in it (D-Bus, compositor)
  target_user.py         the user CoolPilot was installed for
  user_files.py          reads and writes files in the user's home with the user's own rights, so they belong to the user, not root
  hyprland.py            finds the running Hyprland and calls hyprctl
  monitors.py            Displays page: checks, keep or undo, arrangement per set of monitors, plugging in and out
  display_layout.py      its arithmetic: scaled sizes, clean scales, no holes or overlaps
  display_backends/      hyprland, sway, gnome, kde and x11: read and apply an arrangement
  workspaces.py          switch workspaces, move windows (Hyprland)
  night_light.py         blue-light filter via hyprsunset -> hyprsunset.conf
  pointer.py             touchpad/mouse speed (Hyprland, Sway, GNOME, KDE, X11), input.lua
  gpu_mode.py            which GPU draws the desktop

tuning/                  how the laptop is set up
  config_store.py        reads and writes the JSON files in /etc/coolpilot
  profiles.py            profiles, apply order, boot / resume re-apply, factory reset
  stability.py           configurable Stability mode
  fan_mode.py            Default / Stability / Performance / Custom fan mode that sticks
  charge_limit.py        the charge limit put back at boot, and "charge to 100% once"
  backup.py              settings export / import

monitoring/              what the laptop is doing and has done
  blackbox.py            always-on recorder, history store, crash capture
  alerts.py              desktop alerts: checks, and delivery to each user's desktop
  processes.py           memory use per process, freeing cached memory
  crash_diagnostics.py   crash tests and crash history
  repair_report.py       the report for the service center
  conflicting_services.py  asusd, TLP and others that undo CoolPilot's changes

docker_engine/           Docker
  connection.py          the Python SDK when it is installed, else the `docker` command
  containers.py          list, start / stop / remove, limits, logs, commands inside
  container_details.py   what the detail drawer shows
  stats.py  images.py  networks.py  volumes.py
  system.py              disk use and clean-up
  daemon.py              the Docker service: running, starts at boot
```

`backend/tests/` has one `test_<feature>.py` per feature, on the fake sysfs tree that `conftest.py` builds, plus
`demo_server.py`.

### Frontend (`frontend/src/`)

```
main.tsx                 mounts the app
styles.css               all styles
app/
  pages.tsx              every page: id (its URL), label, icon, search keywords, component; and the sidebar sections
  App.tsx                sidebar, page switching, toasts, shared settings
  searchItems.ts         what Ctrl+K can find
  SearchPalette.tsx  icons.tsx
features/                each folder has its pages (<Name>Page.tsx), their parts and a types.ts
  dashboard/             Dashboard
  power/                 Stability mode, Power & CPU, Fans, GPU
  devices/               Battery & Display, Input & Keyboard, Displays, Workspaces, Night Light
  docker/                Docker: one file per tab, the detail drawer, and hooks for the container list and drawer
  vibe/                  Set up Vibe
  omo-agent/             Omo Agent
  processes/             Processes
  wipe-files/            Wipe files: trash, find deleted files, free space, and its texts (wipeText.ts)
  profiles/              Profiles & backup
  alerts/                Alerts
  diagnostics/           History & black box, Repair report, Crash diagnostics
  system/                System & warranty
shared/
  api/client.ts          every request goes through here (adds the token)
  api/types.ts           answers used by several features
  hooks.ts               polling, sensor history, settings, toasts
  format.ts              numbers, dates, labels
  applyResults.ts        turns the result of applying settings into one sentence
  components/            Button, Card, Modal, Toggle, SettingControl, ... (import them from its index.ts)
```

The Docker page keeps the state of all its tabs in `DockerPage.tsx` and its hooks, so switching tabs loses nothing.
There are two dialogs on purpose: `EscapeModal` closes with Esc, `Modal` does not.

### The rest

```
service/            C++ (Qt Core + Network) service, rewrite phase 2, not installed yet: src/main.cpp (env, socket, signals), server.* (socket, caller check,
                    JSON lines), api.* (the calls), sysfs.*, config.* (config.json), settings.* (whitelist), sensors.cpp, gpu.cpp, fans.cpp, keyboard.cpp, hardware.h,
                    tuning.h with profiles.cpp, fanmode.cpp, stability.cpp, chargelimit.cpp, backup.cpp; session.* (desktop sessions, night light setup, alert settings and recording, device name);
                    userfiles.* (files in the user's home), pointer.cpp (pointer speed), nightlight.cpp (night light), blackbox.* + sqlite.* (recorder, history, crash events), crashdiag.* (crash history, crash tests), watcher.* (alert rules, tested by tests/watcher_test.cpp),
                    displaylayout.* (the display arithmetic, tested by tests/layout_test.cpp against tests/golden/layout.json), monitors.* + displaybackends.* + hyprlanddisplays.cpp, swaydisplays.cpp, kdedisplays.cpp, x11displays.cpp, gnomedisplays.cpp + engine.* (the Docker Engine's HTTP API over its socket, without waiting) + docker.* (/api/docker) + gpumode.* (the desktop GPU switch) + gvariant.* (GNOME's text, tested by tests/gvariant_test.cpp against tests/golden/gvariant.json) (the Displays page: keep or undo, remembered layouts, the plug watcher, and a backend per desktop), processes.*, system.* (/api/system, /api/status), report.cpp (repair report), tools.* (run journalctl, dmesg...)
wipe/               C++ (Qt Core) helper for the Wipe files page, with its own README
bar/                C++ (Qt Core) `coolpilot bar` for status bars on the service's socket (`AF_UNIX`, no event loop): src/main.cpp, src/statustext.* (the words of `status` and `bar`, shared with cli/), tests/compare.py (same output as the Python one, plus a check against `coolpilotd`)
cli/                C++ (Qt Core) `coolpilot` command on the service's socket (not installed yet): src/main.cpp; tested by contract/test_cli_command.py
window/             the CoolPilot window in Qt Quick (work in progress, runs from its build folder): src/ (client.* asks the service, poller.* asks one address again and again for the pages, dashboard.* is the Dashboard's data, theme.* follows Omarchy), src/qml/ (one file per page and component; SettingsStore.qml, SettingControl.qml, ValueSlider.qml, FanCurve.qml, SearchPalette.qml, Select.qml, TimeField.qml, ColorPicker.qml, DisplayArrangement.qml + DisplayPlacement.js are shared; files.* reads text files, saves into Downloads and writes the PDF of the repair report; LineChart.qml + Chart.js draw the History charts; Report.js builds the report's HTML; Confirm.qml is the yes/no sheet; WipeText.js, Docker.js and Processes.js hold the words and sums of those pages, so QtQuickTest can run them), tests/ (smoke.py, run-qml.sh, fixtures/)
crashdiag/          standalone crash-test script
systemd/            3 service units + udev rules (systemd distros)
openrc/             3 init scripts + udev rules + elogind sleep hook (OpenRC distros)
ci/                 wipe-test.sh builds and tests the wipe helper and the bar command on Arch; install test on Ubuntu, Debian, Fedora, openSUSE, Arch and Alpine/OpenRC (GitHub Actions)
install.sh / uninstall.sh   detect systemd vs OpenRC and install the matching one
```

## The Qt Quick window (in progress)

`window/` is the CoolPilot window without a browser engine, built page by page (`docs/native-rewrite-plan.md`, phase 1). For now
it has all 21 pages, plus `Ctrl+K` search (Wipe files, Docker and the installers act on the real machine, so try them against the demo server first; the demo fakes Wipe and Vibe but not Docker or Omo Agent). It asks the running service, so the service must be up:

```bash
cmake -S window -B window/build -DCMAKE_BUILD_TYPE=Release && cmake --build window/build -j"$(nproc)"
window/build/coolpilot-window [--port 8790] [--page ID]   # 8790 is the demo server
python3 window/tests/smoke.py window/build/coolpilot-window   # offscreen, against a fake service; any QML warning fails
window/tests/run-qml.sh                                        # sliders, fan curve, display drag, drop-down, time field, tool pages (QtQuickTest)
```

Needs Qt 6.4+ (Core, Gui, Qml, Quick, QuickControls2, Svg, Network, DBus). Rules learned from Vibe, whose components it copies:
no private Qt API, no endless animation (it keeps the window drawing 60 times a second), sparklines are `Shape` paths and not
`Canvas`, and every timer is tied to the window being visible. To see the window without a display, set
`OMARCHY_LOOK_SCREENSHOT=out.png` (and `OMARCHY_LOOK_SIZE=1280x900`, `QT_QPA_PLATFORM=offscreen`).
`OMARCHY_LOOK_TOUR=power,fans` opens pages in turn and `OMARCHY_LOOK_TYPE='/fan\n'` types into the window. Set `QT_FORCE_STDERR_LOGGING=1`:
under systemd Qt writes its warnings to the journal and a broken QML file looks like a blank page. QML types from C++ (`Poller`)
need `import CoolPilot` in every file that uses them. A page can't have a property called `data` (the `Flickable` has one). Anything dragged with the mouse needs `preventStealing: true`, or the scrolling page takes the drag: test it inside a `Flickable`. Only the open page is loaded (hidden ones cost 13 MB). Names used by a page's own delegates can't be `x`, `y` or other `Item` properties (`Cannot override FINAL property`). A property of a parent item is not visible to its children: give the parent an `id`. A model that goes from a value to nothing while its `Loader` is still loaded prints `TypeError`s: keep the last value until the new one arrives (the Docker drawer does).
