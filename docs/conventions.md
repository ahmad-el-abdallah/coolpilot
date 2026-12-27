# Conventions

## Code Style

### C++ (service, window, command, bar, wipe)
- **Format**: `clang-format -i $(git ls-files '*.cpp' '*.h')` (`.clang-format`: LLVM, 4 spaces, 120 columns; made with clang-format 23).
  QML and JS are formatted by hand. `git config blame.ignoreRevsFile .git-blame-ignore-revs` hides the formatting commit from `git blame`
- **Names**: `PascalCase` types, `camelCase` functions and variables, `m_` in front of private members, `CAPITALS` for constants, one
  `camelCase` namespace per service file (`fans::`, `chargeLimit::`)
- **Layout of a .cpp**: its own header, then project, Qt and system includes; everything only that file uses in one anonymous namespace;
  then what the header declares. One header per module
- **Comments** say why, or warn; what a function gives back or refuses belongs above its declaration in the header
- **C++20** (the wipe helper is C++17), Qt 6.4+ (Debian 12 and Ubuntu 24.04 ship 6.4: nothing newer may be used; for example `QTimeZone::UTC` is 6.5). `-Wall -Wextra`
- The service links **Qt Core and Network and SQLite only**; the command and the bar link Qt Core only; the window adds Gui, Qml, Quick,
  QuickControls2, Svg, DBus
- No private Qt API, no `QT_NO_CAST_FROM_BYTEARRAY` escapes, argument lists instead of shell lines when starting programs
- A refusal is an error answer with a sentence the user can read (`{"error": "..."}`, status 400, 403, 404, 409, 500...), never a crash
- One helper for one job: `tools::` runs programs, `session::` runs them as the desktop user, `userFiles::` writes in their home, `Failure`
  carries a refusal, `config::` holds the saved settings. Look there before writing another
- Run the tests built with `-fsanitize=address,undefined` (see below) before trusting a change in the service

### QML (window)
- Basic style of Qt Quick Controls; the theme comes from `theme.*` (Omarchy's colours), fonts are bundled
- One file for each page (`<Name>Page.qml`) and one for each part used twice; shared arithmetic in `*.js` (`Format.js`, `Chart.js`, ...)
- Only the open page is loaded; every timer is tied to the window being visible; no endless animation
- Names used by a page's own delegates can't be `x`, `y` or other `Item` properties; a page can't have a property called `data`
- Anything dragged with the mouse needs `preventStealing: true`

## Testing

- **Contract tests** (`tests/contract/`, pytest): the service and the `coolpilot` command run as programs against a **fake machine** made
  of temporary folders (a sysfs tree, fake programs on the service's whole `PATH`, a fake Hyprland, Sway, KDE, X11, GNOME and Docker
  Engine). Safe anywhere, no root, no hardware. The tests see only the socket, the files it writes and the fake machine. Python is used
  here only as the test harness; nothing of the product is Python
- **ctest** in `service/` (alert rules, display arithmetic, GNOME text reader) and `wipe/` (the engine, trash, free space)
- **Window**: `window/tests/smoke.py` (offscreen, against a fake service on a socket; any QML warning fails), `window/tests/e2e.py`
  (every page against the real service on the fake machine), `window/tests/run-qml.sh` (QtQuickTest: sliders, fan curve, display drag)
- **Bar**: `bar/tests/compare.py` checks the words against `bar/tests/golden.json` and against the real service
- The golden files (`tests/contract/golden/`, `service/tests/golden/`, `bar/tests/golden.json`) were made from the last Python version and
  are not made again; a test is never edited so that the service passes it

### Python (tests only)
- `ruff check .` finds mistakes (`ruff.toml`); there is no formatter for it

## Build & Deploy

- CMake builds each program in its own folder (`<folder>/build`, git-ignored)
- `sudo ./install.sh` builds everything first (a failed build changes nothing), stops the old service, copies the programs to
  `/opt/coolpilot/libexec/`, writes the units or init scripts and the udev rule, and starts the service. It installs the build tools and Qt
  itself on Arch, Debian/Ubuntu, Fedora, openSUSE and Alpine
- Two init systems: the installer detects and installs systemd OR OpenRC (never both)

## Project Structure

The folder tree is in the [README](../README.md#project-structure), and every file is listed in
[development.md](development.md#project-layout).

- **Service**: `api.cpp` has one function per area of `/api/`, which calls the module that does the work; the areas never include `api.h` (it includes them)
- **Window**: a page never imports another page. What two pages need goes in a shared component or `.js` file
- **New page**: add `<Name>Page.qml`, one entry in the page list in `Main.qml` / `SearchData.js`, and a line in `window/tests/smoke.py`
- **New API call**: add it to `api.cpp` and a contract test in `tests/contract/`

## Naming

The naming rules for files, components and tests are in the [README](../README.md#naming-rules). Besides those:

- **Settings keys**: snake_case (`cpu_max_mhz`, `gpu_dynamic_boost`)
- **API paths**: `/api/settings/<key>`, `/api/fans/<n>`, `/api/processes`
- **Config files**: JSON in `/etc/coolpilot/`
- **Database**: SQLite at `/var/lib/coolpilot/blackbox.db`
- **Never renamed**: API URLs, page ids, `COOLPILOT_*` variables, saved JSON keys and database columns
- **Omo Agent**: `omo` in our own code. `omega` stays where something outside depends on it: `/api/omega-agent`,
  the page id `omega-agent`, `COOLPILOT_OMEGA_HOME`, and the engine's own names (`omega_gguf`, `/tmp/omega-serve-<port>.pid`)

## Git

- Generated files are never committed (`.gitignore`: build folders, `__pycache__`)
- The last Python version is the tag `python-last`
