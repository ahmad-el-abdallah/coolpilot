# Development

> ⚠️ **After any code change**: `sudo ./install.sh` builds everything and reinstalls it, and restarts the `coolpilot` service.
> On a machine that still runs the Python version it **switches the hardware to the C++ service**; the way back is the git tag
> `python-last` (`ci/downgrade-test.sh` shows that it works).

## Build and try

Needs CMake, a C++20 compiler, Qt 6.4+ (Core, Network, DBus, Gui, Qml, Quick, QuickControls2, Svg; Test for ctest). `recover/` also needs The Sleuth Kit's library, libfuse 3, zlib and pkg-config.

```bash
for d in service cli bar wipe recover; do cmake -S $d -B $d/build -DCMAKE_BUILD_TYPE=Release && cmake --build $d/build -j"$(nproc)"; done
cmake -S window -B window/build -DCMAKE_BUILD_TYPE=Release && cmake --build window/build -j"$(nproc)"   # also builds coolpilot-tools, for the tests

(cd service/build && ctest)       # the alert rules, the display arithmetic and GNOME's text reader
(cd wipe/build && ctest)          # the wipe engine (temporary files and a tiny tmpfs in a private namespace)
(cd recover/build && ctest)       # finding and restoring deleted files (small images; needs /dev/fuse, skips what isn't installed)
wipe/tests/disk-proof; recover/tests/disk-proof   # on real filesystems in a small virtual machine (ci/small-vm.sh, needs qemu); not run by CI
python3 bar/tests/compare.py bar/build/coolpilot-bar service/build/coolpilotd
python3 window/tests/smoke.py window/build/coolpilot-window    # offscreen, against a fake service; any QML warning fails
python3 window/tests/e2e.py window/build/coolpilot-window service/build/coolpilotd   # every page against the real service on the fake machine
window/tests/run-qml.sh           # sliders, fan curve, display drag, drop-down, time field, tool pages (QtQuickTest)
(cd tests && python -m pytest)    # the contract tests (needs pytest)
shellcheck install.sh uninstall.sh ci/*.sh
clang-format --dry-run -Werror $(git ls-files '*.cpp' '*.h') && ruff check .   # the format and the lint of docs/conventions.md
```

To try the service by hand as a normal user (reads work, writes fail), and the window on it:

```bash
COOLPILOT_SOCKET=/tmp/cp.sock COOLPILOT_CONFIG_DIR=/tmp/cp-conf service/build/coolpilotd &
window/build/coolpilot-window --socket /tmp/cp.sock [--page ID]
```

Without a display, set `OMARCHY_LOOK_SCREENSHOT=out.png`
(and `OMARCHY_LOOK_SIZE=1280x900`, `QT_QPA_PLATFORM=offscreen`); `OMARCHY_LOOK_TOUR=power,fans` opens pages in turn and
`OMARCHY_LOOK_TYPE='/fan\n'` types into the window. The picture is taken after `OMARCHY_LOOK_DELAY_MS` (1800); `OMARCHY_LOOK_OPEN=<url>` opens a
link halfway there (the tests look at what environment it gets). Set `QT_FORCE_STDERR_LOGGING=1`: under systemd Qt writes its warnings to the journal and a
broken QML file looks like a blank page. QML types from C++ (`Poller`) need `import CoolPilot` in every file that uses them.

## Contract tests (`tests/contract/`)

The API checks, against a **running service** in its own process. They see the service only through its Unix socket, the files it
saves and the fake machine around it. By default they start `service/build/coolpilotd`, `cli/build/coolpilot-cli` and
`window/build/coolpilot-tools`; `COOLPILOT_CONTRACT_CMD`, `COOLPILOT_CONTRACT_APPLY_CMD`, `COOLPILOT_CONTRACT_CLI_CMD` and
`COOLPILOT_CONTRACT_TOOLS_CMD` name other binaries (CI points them at the sanitizer builds).

- **The fake machine** (`faketree.py`) is made of temporary folders: a sysfs tree, the config folder, an empty
  `/run/user`, and a `bin` folder that is the service's **whole `PATH`**. A fake program is a script in `bin` (`fake_tool(name, answer)`) that logs
  its arguments and prints what the test told it to; the test reads the log (`tool_calls(name)`).
- **A fake desktop session** (`faketree.add_session()`): a logged-in user (the test's own, since the service isn't root there) with a session bus, and
  with `hypr=True` a running Hyprland. Its programs (`hyprctl`, `swaymsg`, `gsettings`, `xinput`, `pgrep`...) are `fake_script(name, shell)` scripts that log
  their arguments. The service's environment is built from nothing (`test_session_isolation.py` checks that no desktop variable gets in),
  and `COOLPILOT_SESSION_HOME` keeps every file the service writes for the user inside a temporary folder.
- **A fake Hyprland that keeps its state** (`faketree.fake_hyprland()`): a laptop screen and an external one; `hyprctl` answers from a file and `reload` re-reads `monitors.lua` (or the older `hyprland.conf`) like the real one, with its quirks. `hypr_plug(name, plugged)` unplugs and replugs a monitor, `hypr_read()` / `hypr_write()` look at and change the state.
- **Fake Sway, KDE, X11 and GNOME** (`fake_sway()`, `fake_kde()`, `fake_x11()`, `fake_gnome()`): `swaymsg`, `kscreen-doctor`, `xrandr` and `gdbus` keep their outputs in a file (`fake_state_read(name)` / `fake_state_write(name, state)`), `fake_process(comm, env)` for the programs the service looks for in the fake `/proc`.
- **Fake Docker Engine** (`fakeengine.py`, started by `fake_engine(containers=[...], images=[...], ...)`): the Engine's HTTP API on the socket `DOCKER_HOST` names, standard library only, its state one JSON file, every request logged (`engine_requests()`).
- **A test file can change the service's environment** with `SERVICE_ENV = {...}` (the alert tests use a 0.1 s interval); a file that sets `USES_TOOLS = True` talks to `coolpilot-tools` (the window's own routes: Vibe, Omo Agent, Wipe & recover, Virtual machines) instead of `coolpilotd`.
- `test_shapes.py` compares the shape of the main answers with `golden/*.json`. The golden files were made
  from the last Python version and are not made again.
- **Fake VirtualBox** (`window/tests/fake-vboxmanage.py`, also for smoke.py and the screenshots): keeps its machines in `$FAKE_VBOX/machines.json` and logs every call. `COOLPILOT_VBOXMANAGE` names it, `COOLPILOT_VM_HOME` replaces the home, `COOLPILOT_VBOXDRV` the device that says the kernel module is loaded, `COOLPILOT_OS_RELEASE` the distribution, `COOLPILOT_VBOX_TEMPLATES` VirtualBox's scripts, `COOLPILOT_VM_KALI_URL` and `COOLPILOT_VM_ADDITIONS_URL` the download sites, `COOLPILOT_VM_SETTLED_MS` the wait before the installer's files are deleted. Whether machines really start, resize and install is not tested by CI: try it by hand after changing `vms.cpp`.
- `COOLPILOT_WIPE_HELPER` points at the wipe helper and `COOLPILOT_WIPE_HOME` (tests only) is the home it runs in; `COOLPILOT_RECOVER_HELPER` points at the recovery helper. The apply program
  (`coolpilotd --apply`, which gets `--reapply` after sleep or a charger change) puts the saved choices back and exits; it must not start
  listening, or it would delete the running service's socket.

**Environment variables of the service** (all optional; the contract tests set the ones marked *)

| Variable | Default | What it does |
|---|---|---|
| `COOLPILOT_SOCKET` * | `/run/coolpilot/socket` | the Unix socket |
| `COOLPILOT_SYSFS_ROOT` * | `/` | where `/sys` and `/proc` are read from and written to |
| `COOLPILOT_CONFIG_DIR` * | `/etc/coolpilot` | `config.json`, `profiles.json`, `stability.json` |
| `COOLPILOT_RUN_USER` * | `/run/user` | where logged-in users' sessions are looked for |
| `COOLPILOT_ALERT_CHECK_INTERVAL` * | `2` | seconds between looks at the laptop for the alerts |
| `COOLPILOT_CHARGE_CHECK_INTERVAL` * | `30` | seconds between looks at the battery for "charge once" |
| `COOLPILOT_OMARCHY_SHELL` * | `/usr/share/omarchy/shell` | the folder that says this is Omarchy (a low battery alert then borrows the app name that gets past quiet mode) |
| `COOLPILOT_ALERT_RETRY_SECONDS` * | `60` | how often alerts nobody could see are shown again |
| `COOLPILOT_DISPLAY_CONFIRM_SECONDS` * | `15` | how long a display change waits to be kept before it is undone |
| `COOLPILOT_DISPLAY_SETTLE_SECONDS` * | `4` | how long a desktop gets to switch to a new arrangement before it is put back |
| `COOLPILOT_DISPLAY_WATCH_INTERVAL` * | `3` | seconds between looks for a monitor plugged in or out (the contract suite sets 3600 so nothing changes under a test) |
| `COOLPILOT_SESSION_HOME` * | the user's own home | the home folder of every desktop session user: where `~/.config/hypr/input.lua`, `hyprsunset.conf` and the like are read and written. Tests set it so nothing reaches the real home |
| `COOLPILOT_X11_CONF` | `/etc/X11/xorg.conf.d/91-coolpilot-pointer.conf` | where the X11 pointer speed is saved (tests) |
| `COOLPILOT_USER` | `$SUDO_USER`, else the user running it | the desktop user the service works for; the service answers only this user and root. The units set it, because under systemd there is no `SUDO_USER` |
| `COOLPILOT_WINDOW_INSTANCE` | `$XDG_RUNTIME_DIR/coolpilot-window` | the name of the window's single-instance server (tests) |
| `COOLPILOT_WINDOW_CMD` | `coolpilot-window` beside the command | what `coolpilot open` starts (tests) |
| `COOLPILOT_NVCC`, `COOLPILOT_OMEGA_HOME`, `COOLPILOT_VIBE_HOME`, `COOLPILOT_WIPE_HELPER`, `COOLPILOT_WIPE_TRASH_TOPS`, `COOLPILOT_RECOVER_HELPER` | | Omo Agent, Vibe and Wipe & recover (read by the window) |

**Continuous integration** (`.github/workflows/ci.yml`) — every push runs: shellcheck; the C++ programs on Arch twice (`ci/build-test.sh`: as
released, and with `SANITIZE=1`, which builds every program with AddressSanitizer and UBSan and runs ctest, the bar check, the window
smoke and e2e tests, the QtQuick tests and the whole contract suite against those builds, as a normal user in a `--privileged --tmpfs /tmp:exec`
container because the free-space tests need an unprivileged user namespace and the recovery tests need FUSE); Release builds on x86_64 and aarch64 against Ubuntu 24.04's
Qt 6.4 (the oldest Qt supported), with a tarball of `libexec/` as artifact; and an install, use and uninstall of CoolPilot in systemd
containers of Ubuntu, Debian, Fedora, openSUSE and Arch, and in an Alpine/OpenRC container (`ci/distro-test.sh`, against
`ci/Dockerfile` and `ci/Dockerfile.openrc`). Locally:
`podman run --rm --tmpfs /tmp:exec --device /dev/fuse --cap-add SYS_ADMIN -e SANITIZE=1 -v "$PWD:/src:ro" docker.io/library/archlinux:latest bash /src/ci/build-test.sh`.
**Never run the install tests in a `--privileged` container on a real laptop**: it shares the host's `/sys`; mount it read-only
(`-v /sys:/sys:ro`) as `ci/downgrade-test.sh` requires.

The wipe helper doesn't build on Alpine 3.20 (its musl headers lack `STATX_MNT_ID`); the installer leaves it out there and the page says so.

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
session is logged in, so `service/src/desktop/session.cpp` reaches into that user's own D-Bus bus / compositor
socket (the same way alert delivery shows a desktop notification) to read and set it. See
`service/src/desktop/pointer.cpp`.

Monitor arrangement works on five kinds of desktop: `service/src/displays/monitors.cpp` does what is the same everywhere (checks,
keep or undo, the arrangement per set of monitors), `displaylayout.cpp` the arithmetic, and `hyprlanddisplays.cpp`, `swaydisplays.cpp`, `kdedisplays.cpp`, `x11displays.cpp` and `gnomedisplays.cpp` talk to each
desktop. On Hyprland it persists into `~/.config/hypr/monitors.lua` (`hl.monitor({...})` calls - the same native-Lua mechanism
`input.lua` already uses) and is rolled back if Hyprland reports a config error. The traps are in [gotchas](gotchas.md).

The workspace switcher (`service/src/desktop/workspaces.cpp`) is Hyprland only: pure live `hyprctl dispatch` with nothing to
persist. This Hyprland's `dispatch` takes a Lua expression (`hl.dsp.focus({workspace="3"})`,
`hl.dsp.window.move({workspace="3", follow=false, window="address:0x..."})`), not the classic comma-separated form.

**Trying the display code on other desktops** needs no second machine: in a container, `sway` (`WLR_BACKENDS=headless
WLR_HEADLESS_OUTPUTS=2`), `kwin_wayland --virtual --output-count 2`, `mutter --headless --virtual-monitor 1920x1080` (twice) and
`Xorg` with the `dummy` driver all run without a screen. Remove the file capabilities of `sway` and `kwin_wayland` first
(`setcap -r`), or a rootless container refuses to start them.

Night Light (`service/src/desktop/nightlight.cpp`) drives Hyprland's `hyprsunset` daemon, a separate
process from Hyprland itself with its own plain config format: `~/.config/hypr/hyprsunset.conf`
holds one or more `profile { time = HH:MM; identity = true | temperature = N }` blocks, and
`hyprctl hyprsunset <request>` is a live IPC path (`temperature <N>` sets it, bare `temperature`
queries it, `identity` turns the filter off) that never touches that file. Unlike monitors.lua,
hyprsunset has no reload command - the file is only read at process startup - so CoolPilot is the
only source of truth for mode/schedule (hyprsunset can't report either back, same situation as
`keyboard.cpp`), replayed by `nightlight.cpp`'s enforce at boot/resume. It isn't started by default:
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

Saved state lives in `/etc/coolpilot/` (`config.json`, `profiles.json`, `stability.json`).

## Project layout

The [README](../README.md#project-structure) has the short version and the naming rules.

```
service/            coolpilotd (C++, Qt Core + Network), src/:
                      main.cpp (environment, socket, signals, --apply), server.* (socket, caller check, JSON lines), api.* (the calls),
                      system.* (this laptop and its status), processes.* (memory by process)
                      base/      what everything uses: config.* (config.json), failure.h, jsonutil.h, pyformat.* (numbers and errors in Python's
                                 words, which the saved files and the tests keep), timestamp.*, tools.* (running other programs)
                      hardware/  sysfs.* + settings.* (the whitelist), sensors, gpu, fans, keyboard
                      tuning/    profiles, fanmode, stability, chargelimit, backup
                      desktop/   session.* (finding the logged-in users, running programs as them), userfiles.* (files in their home), markedblock.*
                                 (CoolPilot's part of a config file), alerts, watcher (their rules), device (its name), workspaces, pointer, nightlight, gpumode
                      displays/  monitors.* + displaylayout.* + displaybackends.* with hyprlanddisplays.cpp, swaydisplays.cpp, kdedisplays.cpp,
                                 x11displays.cpp, gnomedisplays.cpp + gvariant.*
                      docker/    docker.* (the calls), engine.* (the Docker Engine over its socket), answers, containers, exec, images, registrylogin,
                                 networks, diskuse, stats, daemon
                    tests/ (ctest: watcher, layout, gvariant; golden/)
common/             statustext.*: the words of `coolpilot status` and `coolpilot bar`, compiled into both programs; inhibitor.* (keeps the computer awake) and wipetag.h (the mark a wipe leaves): wipe and recover
cli/                coolpilot-cli: the `coolpilot` command on the socket (src/main.cpp)
bar/                coolpilot-bar: `coolpilot bar` for status bars (AF_UNIX, no event loop); tests/compare.py + golden.json
window/             coolpilot-window (Qt Quick): src/ (client.* asks the service, poller.* asks again and again, dashboard.*, theme.*, instance.*,
                    files.*, icons.*), src/tools/ (usertools.* with vibe, omo, wipe, recover and vms, vmcreate, vbox.*: the calls the window answers itself; helperprocess.*: starts
                    and talks to the two helpers; terminalsetup.*: an installer
                    in a terminal), src/qml/ (the pages and parts), src/icons/, src/fonts/, tests/ (smoke, e2e, qml, screenshots)
                    and tools/ (coolpilot-tools, for the contract tests)
wipe/               coolpilot-wipe: the helper that wipes (Qt Core + DBus), with its own README, ctest and a disk-image proof
recover/            coolpilot-recover: the helper that finds deleted files (Qt Core + DBus, libtsk, FUSE), with its own README, ctest and a disk-image proof
tests/contract/     the contract tests and the fake machine
systemd/            3 service units + udev rules (systemd distros)
openrc/             3 init scripts + udev rules + elogind sleep hook (OpenRC distros)
ci/                 small-vm.sh (a throwaway virtual machine for the disk proofs), build-test.sh (C++ programs on Arch), distro-test.sh (install on 6 distros), downgrade-test.sh (back to python-last), Dockerfiles
install.sh / uninstall.sh   build, install and remove; detect systemd vs OpenRC and install the matching one
```
