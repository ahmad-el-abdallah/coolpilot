# Plan: CoolPilot in C++ and Qt Quick

**Status: approved on 2026-12-26. Phases 0, 1 and 2a–2f are built, 2e and 2f are done on the C++ side (PR #3, draft, branch `qt-window`): workspaces, pointer speed, night light, the display arithmetic and the Displays core with Hyprland, Sway, KDE, X11, GNOME and the plug watcher are done; the desktop GPU switch and alert delivery are done too (2e); Docker and the `coolpilot` command are done (2f); phase 3a–3d are done and 3e (the installer) is written, tested on Alpine/OpenRC only; the day-long comparison is still to do before anyone runs the new `install.sh` on the laptop. Open: the `c0051b0` commit lacks the Co-Authored-By trailer; `sudo ./install.sh` is pending for `charge_limit.py`, `processes.py` and the `desktop/` files, and it **does** change the running Python service: every file it writes in the user's home is now written with the user's own rights (`user_files.as_user`), which only fails on a file root owns (checked on this laptop, read-only: the only ones are 20 old `*.bak.*` copies and an unrelated Raspberry Pi Imager config, none of which is rewritten); `CLAUDE.md` is git-ignored, so its edits live on this machine only.** Update the status of each phase here as it is done, and delete this file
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
| Window, memory | while open | 230 MB (PSS, 3 processes). **Now 86–95 MB** after opening the pages of phases 1a to 1e (95 MB: one tour of all 21 pages, ending on Stability, the heaviest) (70 MB with only the Dashboard; 57 MB with `QT_QUICK_BACKEND=software` earlier) | under 100 MB |
| Window, CPU on the Dashboard | while open | 2%. **Now 0.3%**, and 0 while hidden | under 1% |
| Service, extra CPU for the Dashboard | while open | 1.9%: 28 ms per `/api/sensors`, every 1.5 s. Measured again with the new window: 2.1%, back to idle when the window is hidden | under 0.5% (phase 2) |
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

One top-level folder per program, each with its own `CMakeLists.txt`, as `wipe/` and `bar/` already are. The service joins
them in phase 2, and the folders may merge into one CMake project at the end.

```
window/          the window (phase 1)
  src/           main.cpp, client.* (all HTTP), dashboard.* (a page's data and actions), theme.* and icons.*
  src/qml/       Main, SideBar, one file per page, our own components (copied from Vibe: AppButton, Sheet, Toggle, ...)
  tests/         smoke.py: offscreen, against a fake service
bar/             coolpilot bar for status bars (phase 0)
wipe/            unchanged
service/         the root service (phase 2): src/ has the socket (`server`), the calls (`api`), `sysfs`, `config`, `settings`, sensors, GPU, fans, keyboard; later desktop/ tuning/ monitoring/ docker/ and SQLite for the history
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

- [x] **1a. Frame and Dashboard.** Sidebar with all 21 pages (the ones not built yet open the web page), light and dark with the
      Omarchy theme, messages, the "service isn't running" state, sparklines drawn as one path, the same data, intervals and words as
      the web Dashboard. Nothing is asked while the window is hidden or another page is open.
      **Measured on a hidden Sway session: 74 MB and 0.3% of a core with the Dashboard open (57 MB with the software renderer);
      0 CPU while the window is on another workspace, and it picks up again when it comes back; no NVIDIA device or library
      opened by the window (the card was already awake for other reasons, so "stays asleep" is not proved). Under 100 MB and 1%:
      carry on. Not yet seen on Hyprland.** Programs the window starts don't inherit the Mesa variables it sets for itself.
      The window runs from its build folder (`cmake -S window -B window/build`); `install.sh` and `coolpilot open` are not touched until phase 1 ends.
- [x] **1b. Power:** Stability (presets, per-section Default/Stability, every protection with its own slider), Power & CPU, Fans (mode tiles,
      drag-to-edit curve with keyboard arrows, presets, apply), GPU (readings, power limits, Desktop GPU switch), Battery & Display
      (charge limit, charge to 100% once, low-battery warning). `Ctrl+K` (or `/`) searches pages, every setting and the actions, then
      scrolls to the setting and lets it glow. The same words as the web pages, except that emoji became plain words and icons.
      One `Poller` type asks the service for the pages (only while its page is open and the window can be seen, never twice at once),
      and one settings store does what `App.tsx` does for the web page.
      **Measured with every 1a/1b page opened one after another (hidden Sway, real service): 91 MB and 0.25% of a core with Stability open (the
      heaviest page), 90 MB and 0.15% with Fans; 0 CPU on another workspace. With hidden pages kept loaded it was 106 MB, so only the open
      page is loaded now. The live readings on these pages come every 2 s (the web page asks every 1.5 s): the service is the costly part.**
      Tests: each page loads without a warning and asks for exactly its own endpoints (fixtures copied from the demo server), `/` finds
      a setting and opens its page, an action posts what it says, pages come and go, and `window/tests/run-qml.sh` drags the slider and
      the fan curve with the mouse and the keyboard (QtQuickTest). Not yet checked with the real laptop's buttons, on Hyprland, or on Qt 6.4.
- [x] **1c. Desktop:** Displays (the canvas, a card per display, "Keep these display settings?" with its countdown), Workspaces (drag a window
      card to another workspace, or use its "…" list from the keyboard), Input & Keyboard (touchpad and mouse speed, the Hyprland input.lua,
      keyboard lighting with swatches and R/G/B sliders), Night Light (draft, Apply, hyprsunset restart note). Shared new parts: `Select`
      (drop-down), `TimeField` (HH:MM), `DisplayPlacement.js` (where a dragged display may land, a port of `displayPlacement.ts`), and a small
      `Files` object for input.lua: **no file dialog**, since `QtQuick.Dialogs` is a separate package on Debian and Ubuntu. "Download" saves
      into Downloads; "Apply a file…" asks for the path in a sheet; there is no custom-colour dialog (the sliders reach every colour).
      Every Displays change is sent with `confirm: true`, so the service undoes it unless it is kept.
      **A bug from 1b found on the way:** the Fans curve (and the new display boxes) lose their drag when the page scrolls under the mouse,
      because the page's `Flickable` steals vertical drags. Fixed with `preventStealing`; the tests drag inside a scrolling page and fail without it.
      **Measured (hidden Sway, real service, 1c's four pages opened in turn, ending on Stability, still the heaviest page): 89 MB and 0.35% of a core; 84 MB ending on Displays; 70 MB with only the Dashboard. Under the 100 MB goal, but 11 pages are still to come.**
      Tests: the four pages load without a warning and ask for exactly their own endpoints, `/touchpad speed` finds Input, pages come and go
      (11 in one tour); QtQuickTest covers the placement rules, a drag inside a scrolling page (display and fan curve), `Select`, `TimeField`
      and a slider that only fills in a draft. Not yet checked: real clicks on the laptop (Apply on Displays moves the real screens), Hyprland,
      Qt 6.4.
- [x] **1d. Records:** History (black box card, crash cards that build their charts only when opened, 6 h to 90 days of temperatures, battery power and
      fans with a pointer crosshair and a "show as table" list), Alerts, Profiles & backup, Repair report, Crash diagnostics (tests, the laptop-top
      pad, logs), System (warranty form). New shared parts: `LineChart` (one path per line, nothing moving), `Chart.js` (axis steps, gaps where the
      laptop was off), `Table`, `Console`, `Field`, `Chip`, `CrashCard`, and `Report.js`. **Choices to know about:** the report's "Print / Save as PDF"
      is now **"Save as PDF"** (Qt lays the same words out on A4 with `QPdfWriter`, in QtGui, so no print module and no dialog; saved into Downloads)
      next to "Download as HTML"; backups are exported into Downloads and imported by typing the path (like the Hyprland input.lua).
      The client now sends `DELETE` (it silently became a `GET` before: Alerts "Clear" and deleting a profile would have done nothing), and a
      `Poller` whose address changes drops the old answer and asks again at once (the History range and the report length).
      Search gained "Clear recent alerts" (it also tests `DELETE`).
      **Measured (hidden Sway, real service): 83 MB with History or the report open, 86 MB ending on Stability (still the heaviest page).**
      Tests: each page loads without a warning and asks for exactly its own endpoints, `/backup` finds Profiles, search can send a `DELETE`,
      a 14-page tour; QtQuickTest covers the axis steps, line gaps, stability bands, and that the report holds the serial and the left-out note
      and escapes what it prints. I opened the saved PDF (two pages, tables intact). Not yet checked: real clicks on the laptop, Hyprland, Qt 6.4.
      **Found on the way:** `stability.json` is git-ignored, so the 1b fixture never reached CI; fixed in 1c.
- [x] **1e. Tools:** Processes (filter, sortable columns, Clean RAM, swap), Docker (daemon bar, 6 tabs, the container drawer with 7 tabs), Wipe files
      (list, picker, trash, find deleted, free-space wipe, the badge legend), Set up Vibe, Omo Agent. All 21 pages are native now.
      New shared parts: `Confirm` (one question, two answers), `WipeText.js` (the wipe wording, ported from `wipeText.ts`), `Docker.js` (app groups, filters,
      history), `Processes.js`, `Table` cells that stay on one line (`elide`), and ten icons. **Choices to know about:** the Docker drawer is a centred
      sheet, not a side panel; the Docker view and which groups are closed are kept while the window is open but not between runs (the web page uses
      the browser's storage); files and folders for Wipe are chosen in a list the service provides (`/wipe-files/browse`) or by typing a path, as
      in the web page; Vibe and Omo Agent, which poll every 2 s on the web, poll every 2 s only while their installer runs and every 10 s otherwise,
      and Wipe polls every second only while something is happening (otherwise every 5 s); Docker stats are only asked for on the Resources tab or
      with a drawer open, so the first tab asks for the daemon, availability and containers only (the smoke test checks it).
      Installer logs lose their colour codes. **Measured (hidden Sway, real service): 77 MB on Docker, 73 MB on Wipe, 85 MB on Stability then Docker,
      95 MB on one tour of all 21 pages ending on Stability** (measured again after `Table` stopped building a badge and a button in every cell: the Processes page alone had kept 22 MB behind it, 120 MB on the full tour; those cells are now built only when a cell needs them, 92 MB with Processes added to the 1d tour). Today's runs on the 1d tour read about 98 MB where I measured 86 MB then, so compare numbers from the same day only. Tests: every page asks for exactly its own endpoints, Docker that isn't running,
      a 18-page tour; QtQuickTest covers the process filter and sort, the wipe wording, the picker, the Docker grouping and filters, the stats history,
      the drawer's limits (only filled fields are sent), a container row's buttons, and the exec and log buttons. Not yet checked: real clicks on
      the laptop (Docker, Wipe, Clean RAM and the installers act on the real machine; the demo server on `--port 8790` fakes Wipe and Vibe only, so Docker, Omo Agent and Processes there are the real ones too), Hyprland, Qt 6.4.
- [ ] `coolpilot open` starts the native window. The web page still works next to it.

**Decision point.** Most of the gain is there now. Continue with the service, or stop here and only trim the Python one. *Decided: continue (phase 2 started).*

### Phase 2: the service
Built next to the Python one, which stays in charge of the hardware until phase 3.

- [x] **2a. Contract tests.** `backend/contract/`: 98 tests that start a real service process and see it only through HTTP, the files it saves
      and a fake machine (sysfs tree, config and data folders, an empty `/run/user`, a `bin` folder that is the whole `PATH`). They pass on the
      **Python** service locally and in CI (job "Contract tests"); the old in-process tests (256) stay until phase 4 and guard Python.
      `COOLPILOT_CONTRACT_CMD` points the suite at another program. How to run it and every `COOLPILOT_*` variable: `development.md`.
      **Covered:** security (TCP: token, Host, token in the page), settings and ranges, other laptops, system, sensors, fans, charge limit
      (once, boot, Stability), Stability, profiles, backup, keyboard RGB, the Docker daemon switch, the recorder, alerts, the repair report.
      **Left out, and where it goes:**
      - Vibe, Omo Agent, Wipe files, the user's files: phase 3 moves them into the window, the C++ service won't serve them.
      - Everything that needs a desktop session (monitors, pointer, workspaces, night light, desktop GPU, alert delivery, the night light at
        backup restore): **2e**, with a fake compositor socket and a fake session bus.
      - What Docker answers (containers, logs, exec, limits, stats): **2f**, with a fake Engine on a socket. Only the daemon switch is here.
      - Crashed sessions and history over time (a service killed without a clean shutdown, the minute roll-up, the crash alert): **2d**, with
        a seeded history, once the format below is decided.
      - The 24-hour timeout of "charge to 100% once": a C++ unit test.
      - How the alert watcher decides (a short spike isn't enough, re-arm after cooling or plugging in, "already off at startup" stays quiet,
        no duplicate at 10%): C++ unit tests of the watcher in 2d; the contract only checks that each alert is raised once from the machine's readings.
      - How a notification is built (urgency, timeout, the Omarchy fullscreen bypass): **2e**, with delivery.
      - Pruning and retention, journal against recorder for crash history, the `dmesg` fallback of the repair report: **2d**.
      - The `coolpilot` command (`test_cli.py`): **2f**. The plan didn't mention it before; it is a client of the service, so it moves to
        the socket with the rest.
      **Found on the way:** the Python service reached the real desktop when a test restored a night light (it looks in `/run/user`); the suite
      now points `COOLPILOT_RUN_USER` at an empty folder. The charge check interval was fixed at 30 s; `COOLPILOT_CHARGE_CHECK_INTERVAL` was added.
      **For 2b:** Qt HttpServer is packaged for Qt 6.4 on Ubuntu 24.04, Debian stable and Arch, but binds only a `QTcpServer`, and the socket
      speaks JSON lines (decision table above), so it isn't used.
      **For 2d:** history stays in SQLite (decision 2 above, same `blackbox.db`), so the Python service can read it again if we go back.
- [x] **2b.** `service/` (`coolpilotd`): Qt Core and Network only, one thread, built next to the Python service, **not installed** and
      without unit files. It listens on `COOLPILOT_SOCKET` (default `/run/coolpilot/socket`) and answers the same API paths.
      **Wire format** (one JSON object per line each way, as the table says):
      `{"method": "POST", "path": "/api/fans/1", "body": {...}}` gets `{"status": 200, "body": {...}}`. A body that isn't JSON is sent
      as `"text"` and counts as no body, as Flask's `get_json(silent=True)` did. A connection may ask any number of times. A line over 1 MiB is
      thrown away as it arrives and answered `413`; bad JSON is `400`. At most 64 connections are open (the next gets `503`), one that is silent for 120 s is closed, and a refused caller is answered at its first line or cut off after 5 s. The socket file is open to everybody; the caller's user id
      (`SO_PEERCRED`) decides: root and `COOLPILOT_USER` (else `SUDO_USER`, else whoever runs it) are answered, anybody else gets `403`.
      **Done:** the caller check, the settings whitelist (all 15 settings, same ranges, same messages), sensors, the NVIDIA readings (not
      while the card sleeps), fan curves (read, write, validate, reset), keyboard lighting, `config.json` (written beside and renamed).
      **Tests:** `socket_allowlist.txt` holds the contract tests the C++ service must pass: **36**, of the 117 in the suite. Run it with
      `COOLPILOT_CONTRACT_SOCKET=1 COOLPILOT_CONTRACT_CMD=service/build/coolpilotd pytest contract` (`development.md`). CI builds it on Arch
      with the address and undefined-behaviour checkers and runs the list. New for this step, written against Python first: `test_gpu.py`
      (fake `nvidia-smi`), `test_shapes.py` (every key and kind of value in `/api/settings`, `/api/sensors`, `/api/fans`, `/api/keyboard`
      against `golden/*.json`, so a service that passes the other tests can't break a page), `test_security_socket.py`.
      The words and values of `/api/settings` (`label`, `help`, `unit`, `keywords`, ranges, defaults) are held in `golden/settings_text.json`; the
      sensor values were compared with the Python service once, by hand, and matched (only `15.0` against `15`: the window doesn't tell them apart).
      **Gaps of this step, closed in 2c.** **Known differences:** `40.0` as a fan-curve point is accepted (Qt doesn't keep the difference between `40` and `40.0`; Python refused it);
      a slow `nvidia-smi` (3 s limit) and the 0.2 s wait after a mode change block the one thread, so it answers nobody meanwhile. Moving
      those to a worker comes with "spend less".
- [x] **2c.** Profiles, Stability mode, the fan mode that sticks, the charge limit (and "charge to 100% once", with its watcher), backup, factory
      reset, the keyboard colours at boot, and `coolpilotd --apply [--reapply]`, which is what the boot and resume units will run: it puts the
      saved choices back and exits, and never touches the socket. Same saved keys (`config.json`, `profiles.json`, `stability.json`, including the
      hidden `_before_stability` profile), so going back to Python loses nothing. The 2b gaps are closed: a performance-mode change puts the
      fan mode back, a hand-picked charge limit ends "100% once", `controlled_by` follows Stability mode.
      **Tests:** the C++ service passes **99** contract tests (the allowlist now holds whole files: fans, profiles, stability, charge limit,
      backup, shapes, GPU, socket security). New, written against Python first: the 24-hour timeout of "charge to 100% once" is **not** a C++
      unit test after all (it is a time kept in `config.json`, so a contract test seeds an old one and waits for the watcher), and
      `golden/*_exact.json` holds every word and value of `/api/stability`, `/api/profiles`, `/api/battery/full-once` and `/api/alerts`
      on the fake machine. The fake machine is rebuilt from nothing for each test now (leftovers of one test showed up in the next).
      **Pulled in from later phases, because backup needs them:** the alert *settings* (`/api/alerts` GET, POST and DELETE `recent`; no
      watching or showing yet: 2d), the night light's saved setup (checked and saved; switching it on a desktop was done in 2e), `device_name()`.
      **Left out, and where it goes:** `/api/alerts/test` and alert delivery (done in 2e); `/api/system`, `/api/status` (2d); the night light
      at boot (done in 2e); the warranty route (2d). The charge watcher wakes every `COOLPILOT_CHARGE_CHECK_INTERVAL` (30 s) and reads `config.json`
      even when nothing is active: "spend less" replaces it with a timer that exists only while "100% once" is on.
      **Known differences:** `40.0` as a fan-curve point is accepted (see 2b); `results` objects list their keys in alphabetical order, not in
      the order things were applied (checked: the window never lists them by key). User profiles are listed in the order they were made, as before: the service sorts them by `created`, because a JSON object in C++ keeps its keys sorted.
- [x] **2d.** Black box, history, crash detection (journal and OpenRC), the alert rules, processes, crash tests, repair report, `/api/system`,
      `/api/status`, the warranty. The recorder runs every `COOLPILOT_BLACKBOX_INTERVAL` seconds (2), writes the same `blackbox.db`
      (SQLite through the system `libsqlite3`, not Qt Sql, whose plugin is a separate package on Debian and Ubuntu; same `CREATE TABLE`
      text, `journal_mode=WAL`, `synchronous=FULL`), rolls finished minutes up, prunes hourly, keeps the last two minutes of each crashed
      session, and writes the clean-shutdown marker when SIGTERM ends the loop (`--apply` opens no database and clears no marker).
      **Crash history:** with `journalctl` on the PATH the journal decides (JSON boot list, or the text list of systemd older than 251);
      without it the recorder's markers do (a boot that is not the running one and has no marker was a crash). The repair report asks
      `journalctl -k` for hardware errors and falls back to `dmesg`. Crash tests (`/api/diag*`) run `crashdiag.sh` as the desktop user in
      their own session; the report runs as root. `/proc` for processes and the cache drop are found under `COOLPILOT_SYSFS_ROOT` in
      **both** services now (it was the real `/proc`, so a test could have written the real `drop_caches`).
      **Tests:** the C++ service passes **154** contract tests (of 165; the rest are Docker, 2f, and the TCP security tests). Written against
      Python first: `test_blackbox_schema.py` (golden of `PRAGMA table_info` for the four tables, one recorded row, the marker after a clean stop
      and after a kill), `test_crash_history.py` (a seeded history: crash against clean stop, what is kept, History buckets and markers, a fake
      `journalctl` in both formats), `test_crash_alert.py`, `test_processes.py`, `test_crash_tests.py` (a fake `crashdiag.sh`), `test_report.py`,
      `test_system_info.py`, and more goldens in `test_shapes.py`. The alert rules are a pure class (`service/src/watcher.*`) with 12 QtTest
      cases run by `ctest` in the Arch job: a short spike isn't enough, re-arm only after cooling 5 °C and ten minutes, "already off at
      startup" stays quiet, no duplicate at 10%, the plug re-arms, 94.5 rounds to 94 as in Python.
      **Test harness fixes found on the way:** the fake machine was rebuilt in place, so a 0.1 s recorder sometimes read it half built (a
      reading with boot `unknown`, which then counted as a crashed session); it is swapped in one step now (a link to the tree in use) and
      each file is written in one step. Two tests were changed because they raced a reading the same way in Python (switch the alert off before
      unplugging; wait for a reading of the finished machine). No test was changed to make C++ pass.
      **Not tested:** pruning and retention (3 days of readings, a year of minutes) run once an hour in both services, which no contract test can wait for; the SQL is
      the same text as Python's. A C++ unit test of `prune()` would need the database split from the recorder: left for "spend less".
      **Was left for 2e, and is done there:** showing an alert, retrying the ones nobody saw, `/api/alerts/test`, the night light. Still open: the session variables of the crash test (the script doesn't use them).
      **Known differences:** `journalctl` and `dmesg` are asked on the one thread (up to 15 s, 60 s for the report), so the service
      waits meanwhile; the answer for each finished boot is remembered, so only the first History visit is slow. The recorder writes with
      `synchronous=FULL` on the same thread (milliseconds). Both go to a worker with "spend less". A bad date line in a crash test log
      is skipped by the report (Python answered 400).
- [x] **2e.** The user's session: displays on five desktops, pointer, workspaces, night light, desktop GPU, alert delivery. **Done on the C++ side; the Identify overlay is phase 3.**
      **Done:** the fake desktop session in the contract suite (`faketree.add_session()` makes a logged-in user and, with `hypr=True`, a running Hyprland;
      `fake_script(name, shell)` is a fake program that decides its answer from its arguments; `test_session_isolation.py` fails if the service's
      environment holds `WAYLAND_DISPLAY`, `HYPRLAND_INSTANCE_SIGNATURE`, `DISPLAY`, `SWAYSOCK`, `DBUS_SESSION_BUS_ADDRESS`, `XDG_RUNTIME_DIR` and the like),
      **workspaces** and **pointer speed** (Hyprland, Sway, GNOME, KDE, X11, and Hyprland's `input.lua` with its backup and rollback), 21 new contract
      tests, written against Python first, all passing on both services (the C++ one now passes **174**). C++: `session::runAsUser` (an environment built
      from nothing; as root it drops the supplementary groups, then the group, then the user, in the child before `exec`), `session::hyprctl`,
      `userFiles::write` (hands folders and the file to the user, never through a link), `py::floatRepr` (Python's shortest `repr(float)`).
      **Found on the way:** run as a normal user, a contract test with a fake session would have written into the **real** `~/.config` (the Python code
      asked `pwd` for the home). Both services now ask `session.home(uid)` / `session::home(uid)`, which `COOLPILOT_SESSION_HOME` replaces, and the suite sets it.
      The X11 pointer snippet was fixed at `/etc/X11/xorg.conf.d/`: `COOLPILOT_X11_CONF` moves it (tests).
      **Files in the home** are read, written and copied with the user's own file rights (`setfsuid`, `userfiles.*` and `user_files.py`; see `docs/security.md`), so a link in the home can't make root read or write what the user couldn't. **Not tested** (the tests don't run as root): that files end up owned by the user and not root, `runAsUser` and `userFiles` dropping rights, a link to a root-only file or folder being refused. A link to the user's own file is tested (dotfiles kept in git).
      **Night light** is done too (10 contract tests, Python first, then C++ without changing one): `hyprsunset.conf`'s marked block with Omarchy's own
      profiles commented out, the autostart line, the daemon started in the user's session and left running (`session::startAsUser`), restarted when the file really changed, the temperature pushed until
      it sticks (blocks the one thread for up to 2 s, as Python's sleep did), at boot and after sleep (`--apply`), and in a restored backup. The "can't switch
      the night light yet" stub is gone. The C++ service now passes **185** contract tests.
      **Known differences:** a file the service can't write is an error answer (400) in C++ and an uncaught error (500) in Python's `/api/nightlight`; `3500.0` is
      taken as `3500` (Qt keeps no difference, see 2b). **Not tested:** the schedule's temperature right at the minute it changes.
      **Decided (2026-12-26, with the user): Identify** (the numbers shown on each display) is drawn by the Qt window in phase 3, not started by the
      service: the C++ service answers `/api/monitors/identify` with "not available yet" until then, and the GTK script (`identify_window.py`) goes with Python.
      **The home-folder rule now covers every backend**, Python first: the Hyprland and Sway display files, Omarchy's toggle and state files and the desktop GPU's
      `hyprland.lua` and uwsm env file are read, written and deleted through `user_files` (`read`, `write`, `remove`, `back_up`), never with root's rights.
      **How Displays will be done** (advisor, 2026-12-26), in four commits: (1) `display_layout` as a pure class with a ctest, its expected cases generated
      from Python's `display_layout.py` into a golden file (ordered lists, never a map: `settle` depends on insertion order; `py::round`, ties and the
      `LayoutError` words compared exactly); (2) the core (`monitors`: confirm, keep, revert, a second change within 15 s, remembered per set of monitors, Extend back
      to the last extended layout, rescue of a dark setup, the start-up pass that leaves a working setup alone) with Hyprland and the plug watcher, against a
      **fake compositor that keeps state** (a Python script that prints the monitors it was last given and re-reads `monitors.lua` on `reload`, otherwise every apply
      would wait the 4 s `SETTLE_SECONDS` and fail); the watch interval, `CONFIRM_SECONDS` and `SETTLE_SECONDS` get `COOLPILOT_*` variables, and the suite sets the
      watcher to 3600 s except in the plug-in tests; (3) Sway, KDE and X11; (4) GNOME (a parser for `gdbus` GVariant text). KDE, GNOME and X11 are found through the
      real `/proc` and `/tmp/.X11-unix` (`session.process_env`): they need a fake `/proc` under `COOLPILOT_SYSFS_ROOT` first.
      **Known differences to write down when it is done:** modes of equal area (2560x1080 and 1920x1440, say) in `with_common_modes`: C++ takes the first size the
      source offers, Python takes whichever its set orders first; saved layouts are trimmed to the last 20 by key order in C++ (Qt sorts the keys) and by insertion order in Python;
      `transform: 1.0` is accepted in C++ (as `40.0` in a fan curve).
      **Found on Qt 6.4.2 (Debian 12 container): `QProcess::startDetached` does not run the child modifier** (it does on 6.12), so a program started that way
      would have run as root in the user's session. `startAsUser` is plain POSIX now (no `QProcess`, which would also kill a program that is still running when it is destroyed, that is when `--apply`
      or the service ends): `fork`, `setsid`, a second `fork`, then in the grandchild `setgroups`, `setgid`, `setuid` and `execve`, with a pipe that reports an
      exec failure; the program is an orphan at once, as Python's `Popen(start_new_session=True)` is. A contract test keeps a fake `setsid` alive and checks it
      outlives `--apply` (written against Python first; it failed on the first C++ version). Passes under ASan and UBSan. The whole `service/` also builds on Qt 6.4.2 and its ctest passes there; the contract suite was run on Qt 6.12 only.
      **Displays, step 1 of 4 is done: `service/src/displaylayout.*`**, the whole of `display_layout.py` as a pure class (lists in Python's order, `nearbyint` for
      `round`, the same words for every `LayoutError`), and `service/tests/layout_test.cpp` (ctest "layout"), which compares it with **1,000 cases Python answered**
      (`service/tests/golden/layout.json`, made by `service/tests/make_layout_golden.py`, seeded: running it again gives the same file; cases that depend on set order
      are left out), which cover **every statement and branch** of `display_layout.py` (`coverage run --branch`). Checked that it can fail: changing one constant in `shared()` fails it.
      **Displays, step 2 of 4 is done: `monitors.*` (the core), `displaybackends.*` (the backend list and `find()`) and `hyprlanddisplays.cpp`**, a port of `monitors.py` and
      `hyprland_displays.py`: the checks of what the page sends, the marked block in `monitors.lua` / `hyprland.conf` (with Omarchy's own saved choice dropped, the rollback on
      a new config error and the single backup of the user's own file), keep / revert / a second change within 15 s going back to the last kept layout, a layout remembered
      per set of monitors, Extend going back to the last extended one, the rescue of a dark setup, and the watcher (`QTimer`, two equal looks at `/sys/class/drm/card*-*/status` and
      the desktops' sockets, the first pass after a start only rescues). 56 contract tests (`test_monitors.py`, `test_monitors_plug.py`), Python first, then C++ without
      changing one, against `faketree.fake_hyprland()`: a Hyprland that keeps its state in a file and re-reads `monitors.lua` (or the older `hyprland.conf`) on `reload`, with
      the real one's quirks (`mirrorOf` is a number, a mirror that can't work stays a plain monitor, a config error shows once the block is there). New variables:
      `COOLPILOT_DISPLAY_CONFIRM_SECONDS` (15), `COOLPILOT_DISPLAY_SETTLE_SECONDS` (4), `COOLPILOT_DISPLAY_WATCH_INTERVAL` (3); the suite sets the watcher to 3600 s except in
      `test_monitors_plug.py`. The C++ service passes **242** contract tests. Until step 3 the C++ `find()` knows Hyprland only: a Sway, KDE, GNOME or X11 session answers "not available".
      **Known differences:** a position beyond 1,000,000 is refused in C++ ("invalid position/scale"; Python took any whole number); with more than 20 remembered sets the oldest *by key
      order* go in C++ (Qt sorts the keys) and the new one always stays; `/api/monitors/identify` answers an error until the window draws the numbers (phase 3). `test_a_config_that_never_loads_monitors_lua` only checks where the block lands: the fake `reload` never reads `hyprland.lua`, so applying through it is not covered.
      **Displays, step 3 of 4 is done: Sway, KDE Plasma and X11** (`swaydisplays.cpp`, `kdedisplays.cpp`, `x11displays.cpp`, and `find()` in `displaybackends.cpp`, which picks the
      desktop the way `display_backends/__init__.py` does). 23 contract tests (`test_monitors_sway.py`, `_kde.py`, `_x11.py`), Python first, then C++ without changing one,
      against fakes that keep their state in a file: `faketree.fake_sway()` (`swaymsg`, a real socket file, `wl-mirror` and `pkill` as logging scripts), `fake_kde()`
      (`kscreen-doctor`, `plasmashell` in the fake `/proc`) and `fake_x11()` (`xrandr`, a program with `DISPLAY` in the fake `/proc`, no Wayland socket). KDE, GNOME and X11 are found through
      `/proc`, which both services now read under `COOLPILOT_SYSFS_ROOT` (`session.process_env`). `session::Run` has the program's error output (`err`): Sway and X11 say why they refused in it.
      **Found on the way: `QDir` hides sockets** unless it is given `QDir::System`, so the C++ service would not have found a real `wayland-1` (the night light's daemon start) or
      `sway-ipc.*.sock`: the fakes' sockets were plain files, so no test noticed. `add_session` now binds real Unix sockets (`faketree.socket_file`); with the flag taken out of the night
      light's listing 6 of its 11 tests fail. The C++ service passes **265** contract tests. 
      **Not tested:** the system's `/etc/sway/config` as a starting point (the tests give Sway a config of its own, so the real file on the machine is never read); X11's `xrandr` printing a rate
      without a decimal point.
      **Displays, step 4 of 4 is done: GNOME** (`gnomedisplays.cpp`, and `gvariant.*`, a reader for the GVariant text `gdbus` prints). 15 contract tests (`test_monitors_gnome.py`),
      Python first, against `faketree.fake_gnome()`: a `gdbus` that prints Mutter's `GetCurrentState` in GVariant text (quotes, commas and `<` in a display's name, empty arrays with their
      `@a(...)` mark, interlaced and variable-rate modes) and keeps what `ApplyMonitorsConfig` sets (it also refuses a stale serial). **The reader is compared with Python on 1,691 texts**
      (`service/tests/golden/gvariant.json`, made by `make_gvariant_golden.py`, seeded; ctest "gvariant"): what gdbus prints, by-hand cases for numbers, strings and brackets, seeded random
      values in GVariant dress, and the same with one character taken out, added or changed. A hunt with two other seeds (60,000 and 120,000 texts, `GVARIANT_SEED` / `GVARIANT_COUNT` /
      `GVARIANT_OUT`, then `GVARIANT_GOLDEN=<file> build/gvariant_test`) found what Python's `literal_eval` also accepts: a bare `1, 2` as a tuple, hex, octal and binary numbers
      (gdbus prints a byte as `0x0f`), `'a' 'b'`, `1_000`, a backslash before a line end, and that a line end outside brackets ends the expression; all are in the reader now.
      **Known differences:** a character named with `\N{...}`, sets, bytes, complex numbers, dictionaries whose keys aren't text, numbers beyond 2^53 and brackets nested more than 100 deep are refused
      (Python reads the first five, and raises RecursionError on the last, which the service would have answered with a 500). The C++ service passes **280** contract tests.
      **Displays is done on all five desktops.** More known differences: on KDE and GNOME a mode with no matching id is a 400 "doesn't offer" in C++ and an uncaught `KeyError` (500) in Python;
      `change` and `revert` block the service's one thread for up to `SETTLE_SECONDS` (4 s) while a desktop switches, so the dashboard stalls during an apply (as the night light's 2 s).
      **CI does not look for leaks in the service:** `ci/wipe-test.sh` sets `detect_leaks=0`, so a leak like the watcher's (found locally with LeakSanitizer) would not have failed it.
      A flaky test was fixed on the way: the night light's fake `hyprsunset` says it runs a moment after it is started, and a second request could come first (it failed once in CI on Python).
      **The desktop GPU switch is done** (`gpumode.*`, from `gpu_mode.py`): 20 contract tests (`test_gpu_desktop_mode.py`, Python first): the PCI devices and which one owns the panel, the
      active mode from the Hyprland session's environment, the env file's exact text, the `hyprland.lua` block with its single backup and the round trip, the restart with `uwsm` or `hyprctl`.
      The C++ service passes **300** contract tests.
      **Alert delivery is done** (`session.cpp`, in the `alerts` namespace): notify-send, then gdbus, then busctl, as the user, for every logged-in session; the same command lines as Python
      (critical = stays until dismissed, `-t 0`; normal = 15 s; a low battery goes out as the app `notify-send` on Omarchy to get past quiet mode); `sent` is set when one worked; an alert that found
      no desktop is tried again for an hour, once a minute; `POST /api/alerts/test`. 14 contract tests (`test_alert_delivery.py`), Python first. Two variables are for tests only:
      `COOLPILOT_OMARCHY_SHELL` (the folder that says it is Omarchy) and `COOLPILOT_ALERT_RETRY_SECONDS` (60). Python shows an alert from a thread of its own; the service has one, so it starts the tools without waiting (`runAsUserAsync`, 5 s each, then the next tool, then the next desktop) and a tool that
      hangs does not stop it answering (a contract test with a notification tool that never ends). **Known difference:** the test button (`/api/alerts/test`) waits inside the request, so on a desktop whose tools all hang it
      holds the service for up to 5 s per tool.
      **Identify is decided:** the window draws it (phase 3).
- [x] **2f.** Docker. The rest of the `coolpilot` commands. **Done on the C++ side (5 of 5: Docker reading, actions, logs and exec, changes, registry login, the `coolpilot` command).**
      **Order** (advisor, 2026-12-27): (1) the fake Engine and everything read-only, (2) container actions, (3) logs and exec with Docker's stream framing, (4) pull, prune, network and volume
      changes, (5) the rest of the `coolpilot` commands (`test_cli.py`).
      **Which Python is the reference:** the SDK path, because `install.sh` installs `docker>=7.0`; Python's `docker` command fallback is never what runs. The contract venv now has the SDK
      (`uv add --dev docker`, and CI's contract job installs it), or Python would have taken the fallback and the "Python first" tests would have tested nothing. The C++ service speaks the Engine's HTTP API
      over `DOCKER_HOST` itself (`engine.*`), asynchronously: a slow pull or a container that takes ten seconds to stop must not stop the service answering the window (a contract test stalls the fake Engine).
      To make that possible a connection now answers one line at a time, in order, and an answer may come later (`api::handleAsync`; a connection waiting for one is not closed as idle).
      **Step 1 is done:** `GET /api/docker/` `available`, `containers`, `containers/<id>`, `containers/<id>/details`, `images`, `networks`, `volumes`, `system/df`, `stats` (the 2 s shared answer, one trip at a time), and
      the daemon switch (`daemon/status`, `daemon/<action>`; its 6 contract tests were left out until now). 16 new contract tests (`test_docker_read.py`, Python first); the C++ service passes **336**.
      **Step 2 is done:** `POST /api/docker/containers/<id>/` `start`, `stop` (0 to 600 s, from the body or `?timeout=`; the Engine is given that much longer to answer), `restart`, `pause`, `unpause`, `kill`, `remove`,
      `restart-policy`, `enable`, `disable` and `update` (cpus, memory, swap, cpuset, shares, block I/O weight, the restart policy with its retry limit; sizes written as Docker reads them: `512m`, `1g`, `64mb`).
      Each looks the container up first and acts on its full id, as the SDK does; a 304 ("already so") is success; a 404 anywhere in the failure's words counts as "not found", as in Python. 19 contract tests
      (`test_docker_actions.py`), one with an Engine that stalls on `stop`; the C++ service passes **355**. **Known differences:** a size that is not text or a number is refused with other words; the list of valid
      restart policies in the refusal is a Python `set` there (any order) and sorted here.
      **Step 3 is done:** `GET containers/<id>/logs` (`tail`, `since`, `until` as seconds or as a date) and `POST containers/<id>/exec` (a list of words, or text split the way Python's `shlex.split` does; a
      terminal or not, detached or not, a user). The Engine's stream framing (8 bytes: the stream, three zeros, the length) is read in C++; a container with a terminal sends none. The fake Engine writes
      logs chunked in 7-byte pieces, so a frame is cut anywhere, and starts a command's output after its `101` reply, as a real one does (all at once, the SDK loses it in its own buffer: found writing the fake).
      19 contract tests (`test_docker_logs_exec.py`); the C++ service passes **374**. **Found on the way:** Qt turns a cut-off UTF-8 sequence into one replacement mark per byte and Python into one for the
      part that was right, so `decodeUtf8` is written out (a test with eight damaged sequences). **Known differences:** a date `since`/`until` is read in the forms `YYYY-MM-DD` with an optional `T` or space,
      `HH[:MM[:SS[.f]]]` and `Z` or `+HH:MM[:SS]` (Python 3.11 and later read more); a time with no zone is the machine's own, as in Python; a container with no `Config.Tty` is an error as in Python.
      **Step 4 is done:** `POST images/pull` (name, `name:tag`, `host:port/name`, `name@digest`; asks the Engine, then looks the image up, as the SDK does), `images/<id>/remove`, `images/prune` (the
      filters written the way Docker's library writes them: `{"dangling": false}` -> `{"dangling": ["false"]}`), `networks` (create), `networks/<id>/remove|connect|disconnect`, `volumes` (create), `volumes/<name>/remove`
      and `system/prune` (containers, images, networks, volumes, build cache, in that order; what ran before a failure stays done). 19 contract tests (`test_docker_changes.py`), one with a pull that stalls;
      the C++ service passes **400** with the registry login. The fake Engine learned to pull (from a `registry` in its state), remove, prune, connect and disconnect, and reads `%40` in a path as `@` as the real one does.
      **Known differences:** the words after "Docker pull failed: ", "Docker create network failed: " and the like are the Docker library's in Python (with a URL and the API version) and plain in C++;
      **Registry login (done):** a pull sends `X-Registry-Auth` from the `auths` of `$DOCKER_CONFIG/config.json`, else `~/.docker/config.json`, read again for every pull (the Docker library keeps the first file it read), found the way
      the library finds it (Hub aliases `docker.io`, `index.docker.io`, `https://index.docker.io/v1/`; `identitytoken`; a password with colons; an entry without `auth` sends nothing; a name with `://` or an index with a hyphen at its end is refused before any request).
      7 tests (`test_docker_registry_login.py`). **Still a gap:** `credsStore`, `credHelpers` and `~/.dockercfg` (they need programs this service does not run).
      The fake Engine also answers a plain exec start like dockerd (a bare 200, raw bytes until the connection closes), and the C++ service reads that.
      **Fixed in both on the way:** a container whose `networks` or `blkio_stats.io_service_bytes_recursive` is `null` was left out of the stats entirely (Python raised); it now counts as 0.
      **Known differences:** the words of an Engine failure after "Docker API error: " or "Failed to list containers: " are the SDK's in Python (a URL with the API version) and plain in C++ ("404 Client Error: Not Found (\"...\")");
      an image whose `RepoTags` is `null` is an error in Python and is left out in C++.
- [ ] Spend less: remember where the sensors are instead of searching every 2 s, and wait for kernel events (udev, inotify) instead of
      looking at the monitors every 3 s.
      **Step 5: the `coolpilot` command (`cli/`, target `coolpilot-cli`).** Every command of `cli.py` in C++ (status, bar, stability, mode, fans, profile, gaming, charge, display, alerts, export, import, open, help), talking to the service on its
      socket (`COOLPILOT_SOCKET`, default `/run/coolpilot/socket`) with the same 20 s limit as the Python one. Not installed: the installed `coolpilot-bar` and the Python `coolpilot` still ask the Python service over TCP, so nothing
      is switched before phase 3. `bar/src/statustext.*` holds `describe` and `bar_json` once for both C++ programs (the bar compare test still passes). 29 contract tests (`test_cli_command.py`) run the command as a program, Python first
      (against the Python service over TCP, the token read from the page) and then C++ (against the C++ service); `COOLPILOT_CONTRACT_CLI_CMD` names the command, and CI's Arch job passes the sanitizer build of it. Output is UTF-8 whatever the locale.
      A change made without a terminal shows a notification through `notify-send` as before.
      **Known differences:** "CoolPilot isn't running" names the socket, not `http://127.0.0.1:8787`; a refusal without words is "HTTP 404", not Python's "HTTP Error 404: NOT FOUND"; `export` and `status --json` indent by 4 and sort their keys (Qt);
      `open` starts `coolpilot-window` (from `COOLPILOT_WINDOW_CMD`, next to the command, or on the PATH) and `--browser` goes away with the web page; the profile name is percent-coded into the path, and the C++ service now reads percent coding in a path piece as Flask does (so a name like `Q? 100% #1` works). A piece that decodes to a `/` (`%2F`) or a NUL matches nothing (404), as in Flask, so no piece can reach a file name as a path; a profile named `A/B` can be saved but not applied by URL, in either, and the C++ command (which codes the `/`) is refused too.
      **For phase 3:** the window has no single-instance or bring-to-front behavior yet (the GTK one asks the compositor to focus its window), so `coolpilot open` twice opens two windows; and a connection answers its requests in order,
      so the window's client must not send a pull or a stop on the connection its pollers use, or the dashboard freezes for that call.
- [ ] Run it for a day beside the Python one, reading only, and compare the readings.

### Phase 3: the switch
Nothing here is installed by itself: the Python service stays in charge on the laptop until the user runs the new `install.sh`, and that waits for
the day-long comparison at the end of phase 2. The branch carries the work in steps, each tested and committed on its own.

**Inventory (2026-12-27).** 122 `/api` routes in Flask. The C++ service answers all but 21, which move into the window (3b): `vibe` (4), `omega-agent` (4),
`wipe-files` (13). `/api/monitors/identify` answers an error until the window draws the numbers (3c). Nothing in the window opens its own page in a
browser (`pageUrl` has no user); the only link out is ASUS's warranty checker.

- [x] **3a. The window talks over the socket.** `Client` has two ways: the C++ service's socket (one JSON line each way, **one connection per request**, so a
      pull or a stop never holds up a poll) and, until the switch, the Python service over HTTP. Picked by `--socket`, `--port`, `COOLPILOT_SOCKET`,
      `COOLPILOT_PORT`, else `/run/coolpilot/socket` when it is there, else HTTP on 8787, so the window keeps working on the laptop as it is now and
      uses the new service by itself after the switch. `smoke.py` runs the window on a fake socket too; `window/tests/e2e.py` runs every page against the
      **real** `coolpilotd` on the contract tests' fake machine (CI's Arch job). Pages that ask for Vibe, Omo Agent and Wipe files get a 404 from the service until 3b.
- [x] **3b. Vibe, Omo Agent and Wipe files move into the window** (they act as the user anyway). `Client` answers those paths in the window process, so no page changes;
      `backend/tests/test_vibe_app.py`, `test_omo_agent.py` and `test_wipe_files.py` are the spec. Closing the window while a wipe runs asks first.
- [x] **3c. What the GTK window did:** one window at a time (a per-user local server name: a second start tells the first and exits 0, which brings itself to the front through
      `hyprctl` or `swaymsg` as `cli.py` does), and the Identify numbers drawn by the window.
- [x] **3d. The bar on the socket.** `coolpilot-bar` now talks JSON lines on `AF_UNIX` (`COOLPILOT_SOCKET`, default `/run/coolpilot/socket`), still without an event loop and without `QRegularExpression` or a token round-trip. Measured against `coolpilotd` on the fake machine: 4.2–4.9 ms CPU per run (**0.08–0.10%** of one core at 5 s, down from 7.8 ms / 0.16% over TCP). `bar/tests/compare.py` now compares `coolpilot-bar` over a keep-alive Unix socket against Python's `coolpilot bar` over HTTP (all 7 status cases, C locale, 403 refusal, unreadable answer, service down) and also checks it against the real `coolpilotd` (wired into `ci/wipe-test.sh`).
- [x] **3e. `install.sh`, `uninstall.sh`, the units** (written 2026-12-27; **not run on the laptop**: it switches the hardware from the Python service to `coolpilotd`, which waits for the day-long comparison and the user's go-ahead; the pending Python `sudo ./install.sh` therefore needs a checkout of tag `python-last`). Builds everything in a user-owned temp folder first (a failed build leaves the old install running), then stops the old service with its old script, replaces `/opt/coolpilot` with `libexec/{coolpilotd,coolpilot-cli,coolpilot-bar,coolpilot-window,coolpilot-wipe}` (one folder: the command finds the window beside itself, the window finds the helper in `/opt/coolpilot/libexec`), `/usr/local/bin/coolpilot` is a small `sh` wrapper (`bar` → `coolpilot-bar`, else `coolpilot-cli`), installs the build packages itself on Arch, Debian/Ubuntu, Fedora, openSUSE and Alpine, `--no-window` leaves out the window. Tested on Alpine 3.20 in podman (install, reinstall over it, answers to the user and root and refuses others, uninstall); **systemd path and the other distros are for CI**, whose `distro-test.sh` now checks the socket instead of the web page. Wipe helper doesn't build on Alpine 3.20 (musl headers lack `STATX_MNT_ID`), so it stays off there. **Don't run the container tests with `--privileged` on a real laptop's `coolpilot import`/boot steps: the container shares the host's `/sys`.** Original plan: Qt packages instead of Python, venv, Node and WebKitGTK; ready-made program or build; same service names and folders;
      stops the old service before the new one starts, so two never write to the hardware. **Trap:** under systemd neither `COOLPILOT_USER` nor `SUDO_USER` is set, so `coolpilotd`
      would answer only root: the units pass `COOLPILOT_USER`. `RuntimeDirectory=coolpilot` for the socket; boot, resume, the udev rule, the OpenRC scripts and the sleep hook run `coolpilotd --apply [--reapply]`;
      `/usr/local/bin/coolpilot` runs `coolpilot-cli`; the launcher entry runs `coolpilot open`. `/etc/coolpilot` (with the token) and `/var/lib/coolpilot` stay as they are.
- [x] CI: the Arch job now runs twice (`SANITIZE=1` builds wipe, bar, cli, window and service in Debug with ASan and UBSan and runs every test against them; checked locally: all pass), install tests on the same six distros (done in 3e), and a `release-build` job builds every program in Release on x86_64 and aarch64 against Ubuntu 24.04's Qt 6.4 and uploads a tarball of `libexec/` (Qt is linked dynamically, so the tarball needs the same Qt major version; `install.sh` still builds from source).
- [x] Check going back (2026-12-27, `ci/downgrade-test.sh`, Alpine/OpenRC in rootless podman, `/sys` mounted read-only; tag `python-last` exists). New version installed and used, then the tag's `install.sh --no-window` over it: the Python service answers on 8787, **no `coolpilotd` keeps running next to it**, `config.json` and the token are byte-identical, history is kept (the Python service goes on recording), and updating to the new version again works. The Python installer leaves `/opt/coolpilot/libexec` in place (unused). Not in CI: it needs the tag and a read-only `/sys`.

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
