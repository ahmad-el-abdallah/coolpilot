# CLI Reference

The `coolpilot` command is installed to `/usr/local/bin/coolpilot`.

## Commands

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
coolpilot open [--browser]            # open the window, or use a browser instead
coolpilot help                        # list the commands
```

## Details

### `coolpilot status`
```bash
$ coolpilot status
CoolPilot · ASUS TUF Gaming A15
Stability mode: off · Performance mode: Balanced
CPU 55°C at 2.80 GHz · GPU 42°C
Fans 2300 / 1800 rpm (default fan mode)
Battery 78% on battery · charge limit 80%
```

### `coolpilot bar` — Status Bar JSON
```bash
$ coolpilot bar
{"text":"󰈐 55°","tooltip":"CoolPilot · ASUS TUF...\nLeft-click: open · Right-click: Stability on/off · Middle-click: next mode","class":["normal"],"alt":"balanced"}
```
- **Waybar/Omarchy bar**: Use as `command` module
- **Click actions**: Left=open, Right=Stability toggle, Middle=next mode

### `coolpilot stability on|off|toggle`
```bash
coolpilot stability on      # enable Stability mode
coolpilot stability off     # disable, restore previous
coolpilot stability toggle  # flip current state
```

### `coolpilot mode silent|balanced|turbo|next`
```bash
coolpilot mode balanced     # set platform profile
coolpilot mode next         # cycle: quiet → balanced → performance
```
Aliases: `silent`=`quiet`, `turbo`=`performance`

### `coolpilot fans default|stability|performance`
```bash
coolpilot fans default      # factory firmware curves
coolpilot fans stability    # anti-freeze curve (sticks across boots)
coolpilot fans performance  # faster fans for long heavy loads (sticks too)
```
Custom curves set via web UI → become "custom" mode automatically.

### `coolpilot profile [name]`
```bash
coolpilot profile           # list all profiles (* = active, (at boot) = boot profile)
coolpilot profile Gaming    # apply profile by name (case-insensitive)
```

### `coolpilot gaming`
Shortcut for `coolpilot profile Gaming` — max performance profile.

### `coolpilot charge full|cancel|NN`
```bash
coolpilot charge full       # charge to 100% once, then restore limit
coolpilot charge cancel     # cancel the 100% charge
coolpilot charge 80         # set charge limit to 80%
```

### `coolpilot display [extend|duplicate|internal|external]`
```bash
coolpilot display           # list the displays
coolpilot display duplicate # the same picture on all of them
coolpilot display external  # external display only
```
Like Win+P on Windows; handy as a keyboard shortcut. Applies at once, without the "keep these settings?" question.

### `coolpilot alerts [on|off|test]`
```bash
coolpilot alerts on         # enable desktop alerts
coolpilot alerts off        # disable
coolpilot alerts test       # send test notification
coolpilot alerts            # show status + configured alerts
```

### `coolpilot export [file]`
```bash
coolpilot export            # print JSON to stdout
coolpilot export backup.json # save to file
```
Exports: profiles, stability config, preferences (incl. charge limit, keyboard lighting and night light), device info.

### `coolpilot import <file>`
```bash
coolpilot import backup.json
```
Restores settings from export. Shows warnings for mismatched hardware.

### `coolpilot` / `coolpilot open`
Opens the CoolPilot window (`app_window.py`), or focuses it if it's already open. Keys: `F5` / `Ctrl+R` reload,
`Ctrl` `+` / `-` / `0` zoom, `Ctrl+W` / `Ctrl+Q` close. Without a desktop (e.g. over SSH) it prints the address instead.

With `--browser`, or when the window can't be shown (no WebKitGTK), it opens `http://127.0.0.1:8787/` in a browser:
- Omarchy: `omarchy-launch-or-focus-webapp`
- Chromium family: `--app=` window
- Fallback: `xdg-open`

## Implementation

`coolpilot bar` runs every few seconds in a status bar, so `/usr/local/bin/coolpilot` runs the small C++ program
`/opt/coolpilot/libexec/coolpilot-bar` (`bar/`) for it when `install.sh` could build it (CMake, g++, Qt 6 base), and the Python
command otherwise. One run costs about 8 ms of CPU instead of 62 ms (measured through the wrapper). Both print the same JSON: `bar/tests/compare.py` checks it
on fixed answers, so change `bar_json` and `describe` in `cli.py` and `bar/src/main.cpp` together.

`cli.py` uses stdlib only (`urllib`, `json`, `subprocess`) — runs from service venv without importing the app.

Token is scraped from the served HTML page:
```python
def _token() -> str:
    with urllib.request.urlopen(f"{BASE}/") as r:
        page = r.read().decode()
    return re.search(r'name="coolpilot-token" content="([^"]+)"', page).group(1)
```

Any local process can read the token; web pages cannot (same-origin policy).