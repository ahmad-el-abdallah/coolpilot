# Plan: CoolPilot in C++ and Qt Quick

**Status: approved on 2026-12-26. Phase 0 is built; phase 1 has not started.** Update the status of each phase here as it is done, and delete this file
when the last one is: by then the other docs describe the result.

**Goal:** the same CoolPilot, using as little of the laptop as possible. React, Flask, Python and WebKitGTK go; C++20 and Qt 6
replace them, the way Vibe (`~/Documents/vibe`) is built.

## What it costs today

Measured on the FA507NVR, 2026-12-26. CPU is in percent of **one** core.

| Part | When it runs | Today | Target |
|---|---|---|---|
| `coolpilot bar` (status bar, every 5 s) | always | 1.2% CPU: each run starts Python, 62 ms of CPU. **Now 0.16%** (7.8 ms, measured through the `coolpilot` wrapper the bar calls), done in phase 0 | 0.2% |
| Service, CPU | always | 0.9% | under 0.4% |
| Service, memory | always | 54 MB (RSS) | under 20 MB (RSS) |
| Window, memory | while open | 230 MB (PSS, 3 processes) | under 100 MB |
| Window, CPU on the Dashboard | while open | 2% | under 1% |
| Service, extra CPU for the Dashboard | while open | 1.9%: 28 ms per `/api/sensors`, every 1.5 s | under 0.5% |
| Installed size | on disk | 27 MB, plus WebKitGTK (137 MB) | under 10 MB, plus Qt |

What the targets rest on:

- **Window:** Vibe's window, measured the same way (hidden Sway session, 1920×1080, demo data), takes 79 MB, or 66 MB when Qt draws
  with the CPU only. It was idle; a live Dashboard is not, so the CPU target still has to be proved.
- **Command and service memory:** `coolpilot-wipe`, our own Qt Core program, starts and ends in 6 ms of CPU, and takes 14 MB (RSS) while running.
- **Service CPU is the least certain.** 58% of what the service uses itself is time inside the kernel (reading sensors, writing the
  black box). C++ doesn't make that faster. The saving has to come from reading fewer files, less often.

**What this says about the order:** the status bar and the window hold most of the gain. The service is the largest and riskiest part to
rewrite and gains the least: about 40 MB and half a percent of a core.

## Three changes to the idea

The stack is right: Qt Quick Controls (Basic), Qt Svg, C++20, Qt Core, Network, DBus, Concurrent. Vibe proves it on this laptop,
and its parts can be reused. But CoolPilot isn't Vibe, so three things differ.

1. **Two programs, not one.** Vibe is a window that runs as the user. CoolPilot also has to write to the hardware as root, record the
   black box and re-apply settings while no window is open. A window as root is unsafe, and a window that never closes isn't light.
   So: a small root **service** without any interface, and a **window** that runs as the user and is gone when closed.
2. **Keep SQLite, for the history only.** Settings are JSON files already and stay so. The black box writes a row every 2 seconds and
   must survive a freeze in the middle of a write; it holds about 130,000 rows for 3 days and up to 525,000 for a year. As JSON the
   whole file would be rewritten each time. SQLite is one small library that every distro has, and the recorded history stays valid.
3. **The window first, the service last.** The native window can talk to today's service, so every step can be used and undone.
   Replacing both at once would leave nothing to compare with when a fan curve is wrong.

## The result

```
coolpilot         window, as the user      Qt Quick, Controls (Basic), Svg, Network, DBus, Concurrent
   │                                       also the `coolpilot status|mode|bar|…` commands, which load no Qt Quick
   │  /run/coolpilot/socket, JSON lines
   ▼
coolpilotd        service, as root         Qt Core, Network, DBus + SQLite. No GUI libraries
   │
   └─ sysfs · hwmon · nvidia-smi · the user's session (Hyprland, Sway, GNOME, KDE, X11) · docker

coolpilot-wipe    as the user              exists already, stays as it is
```

| Question | Choice | Why |
|---|---|---|
| How they talk | A local socket, one JSON object per line, as `coolpilot-wipe` does | No web server and no open port. Not D-Bus: every answer is JSON today, so the calls carry over one to one |
| Who may talk | Root and the user CoolPilot was installed for, checked with `SO_PEERCRED` | Better than today, where any local program can read the token from the page. Replaces the token and the Host check |
| Names of the calls | Exactly the current API paths (`POST /api/fans/mode`) | The same tests run against the old and the new service. Existing rule: API names are never renamed |
| Live readings | The window asks while it is visible; the service answers all askers from one reading | Nothing is read when nobody looks |
| `coolpilot` commands and `bar` | A separate small binary or an early exit in `main`, decided by measuring | Linking Qt Quick would make each start slower |
| Vibe, Omo Agent, Wipe files | Move from the root service into the window | They act as the user anyway, so root has no business there. Closing the window while a wipe runs has to ask first |
| Displays, pointer, night light, workspaces | Stay in the service | "Undo after 15 s" and "monitor plugged in" must work without a window |
| Docker | The `docker` command, only while its page is open | Replaces the Python SDK. Stays in the service, which can use Docker without the user being in the `docker` group |
| Charts, fan curves, display canvas | Drawn with Qt Quick Shapes | No Qt Charts: one more big library for a few lines |
| Repair report | HTML export stays; the PDF is written by Qt (`QPdfWriter`) | There is no browser to print from |
| Graphics | Integrated GPU only, as in Vibe's `main.cpp` | The NVIDIA GPU must stay asleep |
| Oldest Qt | 6.4 | What Ubuntu 24.04 and Debian 12 ship. Vibe has the same limit |
| Folders | `/opt/coolpilot`, `/etc/coolpilot`, `/var/lib/coolpilot`, service names: unchanged | Updating keeps every setting, and going back stays possible |

### Source layout

```
src/
  common/        JSON lines, running programs, paths           (from Vibe: proc, util)
  service/       hw/ desktop/ tuning/ monitoring/ docker/ calls/   the folders of backend/coolpilot, one to one
  window/        backend, models, theme                        (from Vibe: models, theme)
  cli/           the terminal commands
  qml/           Main, one file per page, our own components   (from Vibe: AppButton, AppField, Tabs, Toggle, Sheet, Dropdown, …)
tests/           contract/ (against a running service), unit tests, window tests
wipe/            unchanged
```

Vibe's files are copied, not shared as a library: two apps with their own release dates shouldn't break each other.

## What gets lost

- **CoolPilot in a browser.** Without a web server there is no `http://127.0.0.1:8787` and no `coolpilot open --browser`.
- **Installing without a compiler or a matching download.** Today Python runs anywhere. Then we need ready-made programs per release
  (built on Debian 12, as Vibe does) and building from source on Alpine and other processors.
- **Proven code.** About 10,200 lines of Python, 6,600 of TypeScript and 256 tests, with fixes for traps that were found on real
  machines (`docs/gotchas.md`). Each of them has to survive the move.
- **Some safety.** A mistake in Python raises an error; in C++ it can corrupt memory, here as root. See the rules below.

## Phases

Every phase ends with something that works, installed and used on this laptop before the next one starts.

### Phase 0: before the rewrite
- [x] Open a PR for `displays-like-windows` and merge it, so there is one version to copy from (PR #1).
- [x] Write `coolpilot bar` in C++ against today's service (`bar/`). Removes the largest constant cost at once, and is the first piece of the new CLI.
      Built by `install.sh` under the same condition as the wipe helper; the `coolpilot` wrapper uses it for `bar` and falls back to Python.
      `bar/tests/compare.py` checks it prints the same as the Python command, in CI.
- [ ] Keep the measuring script in the repo (`bin/measure`), so every phase is measured the same way. *(Not done: the numbers above came from ad-hoc commands.)*
- [x] Tag the last Python version, to go back to: `python-last`.

### Phase 1: the window, on today's service
Talks to `127.0.0.1:8787` through one class (`Client`), which later switches to the socket without touching a page.

- [ ] **1a. Frame and Dashboard.** Sidebar, page switching, `Ctrl+K`, messages, light and dark, the "service isn't running" state, sparklines.
      **Then measure. If the open Dashboard isn't under 100 MB and 1%, find out why before building more pages.**
- [ ] **1b. Power:** Stability, Power & CPU, Fans (curve editor), GPU, Battery & Display.
- [ ] **1c. Desktop:** Displays (canvas), Workspaces (drag and drop), Input & Keyboard (color picker), Night Light.
- [ ] **1d. Records:** History (charts), Alerts, Profiles & backup, Repair report (PDF), Crash diagnostics, System.
- [ ] **1e. Tools:** Processes, Docker (6 tabs and the detail drawer), Wipe files, Set up Vibe, Omo Agent.
- [ ] `coolpilot open` starts the native window. The web page still works next to it.

**Decision point.** Most of the gain is there now. Continue with the service, or stop here and only trim the Python one.

### Phase 2: the service
Built next to the Python one, which stays in charge of the hardware until phase 3.

- [ ] **2a. Contract tests.** Turn the tests that go through the API into tests of any running service: fake sysfs
      (`COOLPILOT_SYSFS_ROOT`), and fake `hyprctl`, `docker`, `nvidia-smi` as small scripts on `PATH`. They must pass on the **Python**
      service first. Tests that replace Python functions from inside can't be reused and are rewritten this way.
- [ ] **2b.** Socket, caller check, settings whitelist, sensors, fans, keyboard, GPU.
- [ ] **2c.** Profiles, Stability, fan mode, charge limit, backup, boot and resume.
- [ ] **2d.** Black box, history, crash detection (journal and OpenRC), alerts, processes, crash tests, repair report.
- [ ] **2e.** The user's session: displays on five desktops, pointer, workspaces, night light, desktop GPU.
- [ ] **2f.** Docker. The rest of the `coolpilot` commands.
- [ ] Spend less: remember where the sensors are instead of searching every 2 s, and wait for kernel events (udev, inotify) instead of
      looking at the monitors every 3 s.
- [ ] Run it for a day beside the Python one, reading only, and compare the readings.

### Phase 3: the switch
- [ ] `Client` uses the socket. Vibe, Omo Agent and Wipe files move into the window.
- [ ] `install.sh`: Qt packages instead of Python, venv, Node and WebKitGTK; ready-made program or build; same service names and folders;
      stops the old service before the new one starts, so two never write to the hardware. `uninstall.sh` too.
- [ ] CI: build, tests with memory checking (ASan, UBSan), install tests on the same six distros, release builds for x86_64 and aarch64.
- [ ] Check going back: install the tagged Python version over it and see that settings and history are still there.

### Phase 4: clean up
- [ ] After two weeks of daily use, remove `backend/`, `frontend/`, the web page and the Node steps.
- [ ] Rewrite README, `CLAUDE.md` and `docs/` for the new code, new screenshots, and note the measured numbers in the table above.

## Rules while rewriting

- **No new features** until phase 3 is done, and bugs found on the way are fixed in both versions or written down.
- **Hardware writes only through the whitelist**, checked against the firmware's live limits, as `hw/sysfs.py` does.
- **Files on disk keep their format**: `config.json`, `profiles.json`, `stability.json`, `blackbox.db`.
- **The service parses as little as possible from outside**: size limit per line, argument lists instead of shell lines, and systemd's
  own restrictions on the service.
- **Each gotcha in `docs/gotchas.md` gets a test** before its code is ported.

## Risks

| Risk | What we do |
|---|---|
| A wrong fan curve or power limit reaches the hardware | Contract tests on fake sysfs, a day of comparing, the old service in charge until phase 3 |
| Losing the last seconds before a freeze | The same SQLite settings (`WAL`, `synchronous=FULL`), and a test that kills the service in the middle of writing |
| Qt differs between distros (6.4 to 6.12) | CI builds on the oldest; no private Qt parts; QML shipped as source, as in Vibe |
| It ends up less light than hoped | Measured in phase 1a, before most of the work |
| It never gets finished | Every phase is usable by itself, and phase 1 is a sensible place to stop |

**Only you can test on the real laptop:** restart, sleep and wake, charger in and out, Fn+F5, plugging in a monitor, a real freeze.
Each phase ends with a short list of these.

## Decided by the user (2026-12-26)

- **The browser version goes.** No web server and no `http://127.0.0.1:8787` after phase 3.
- **The look is Vibe's**, following the Omarchy theme.

- **Only the account CoolPilot was installed for (and root) may control it.** This laptop has just one personal account.
