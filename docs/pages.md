# Pages Reference (20)

All pages accessible via sidebar navigation or `Ctrl+K` search.

---

## 1. Dashboard
**Live overview** with sparklines (90s history):
- **Stability mode** hero card — toggle on/off
- **CPU** — temp, clock, usage, load
- **GPU** — temp, power, usage (shows 💤 when suspended)
- **Battery** — charge, draw, health, "Charge to 100% once" widget
- **Cooling** — CPU/GPU fan RPM, SSD temp
- **Memory (RAM)** — used/total/available %, module temps, usage sparkline
- **Quick mode switch** — Stability, Quiet, Balanced, Performance, Gaming
- **Factory reset** — modal with options

---

## 2. Stability Mode
**Configurable protections** against freezes/resets:
- **Sections**: Heat, CPU, Limits, GPU, Battery, Fans
- Each item: enable/disable, customize value, see recommended
- **Live apply**: changes take effect immediately while Stability is on
- **Disable item** → restores pre-Stability value
- **Fans**: enable/disable + choose preset (stability/silent/balanced/cool/max)
- **Boot toggle**: apply Stability at startup
- **Status badges**: applied / different / off / firmware / unsupported

---

## 3. Power & CPU
**Performance mode & CPU tuning**:
- Platform profile (Silent/Quiet/Balanced/Performance/Turbo)
- CPU boost on/off
- CPU max/min frequency (MHz)
- CPU energy preference (power/balance_performance/performance)
- CPU power limits (PL1/PL2/PL3 in watts) — from asus-armoury
- Shows 🔒 when firmware locks range (on battery)

---

## 4. Fans
**Custom fan curves** (ASUS hwmon `asus_custom_fan_curve`):
- **2 fans**: CPU fan, GPU fan
- **8-point curves**: temp (°C) vs PWM (0-255), must be monotonic
- **Presets**: stability, silent, balanced, cool, max
- **Modes**: Default (factory), Stability (anti-freeze), Custom (user)
- **Visual editor**: drag points, real-time preview
- **Reset** → factory curves

---

## 5. GPU
**NVIDIA GPU limits** (asus-armoury):
- GPU Dynamic Boost (watts) — extra power borrowed from CPU budget
- GPU temperature target (°C) — throttles to stay under
- Shows current power state, temp, watts, usage, P-state
- 🔒 when locked on battery (Dynamic Boost = 0W)

---

## 6. Battery & Display
- **Charge limit** (20-100%) — extends battery life when plugged in
- **Charge to 100% once** — temporary override for trips
- **Screen brightness** (sysfs backlight)
- **Keyboard backlight** (0-max brightness)
- **Panel overdrive** (on/off) — faster pixel response

---

## 7. Input & Keyboard
- **Touchpad speed** (-1.0 to 1.0) — Hyprland/Sway/GNOME/KDE/X11
- **Mouse speed** (-1.0 to 1.0) — same backends
- **Keyboard RGB**: mode (static/breathing/color_cycle/strobe), color, speed
- **Download Hyprland input.lua** — export current config
- **Upload Hyprland input.lua** — apply with backup/rollback

---

## 8. Displays (Hyprland only)
**Monitor arrangement** via drag-and-drop canvas:
- Position (x,y), resolution, scale, transform (0-3)
- Primary, mirror, enable/disable
- Persists to `~/.config/hypr/monitors.lua` (CoolPilot marked block)
- Backup/reload/rollback on config error
- `disabled = true/false` required (not `mode="disable"`)

---

## 9. Workspaces (Hyprland only)
**Live workspace switcher** (10 fixed slots):
- Shows windows per workspace (title, class, floating)
- Click to switch workspace
- Drag window → move to workspace (with follow option)
- Uses `hyprctl dispatch hl.dsp.focus/move` (Lua expressions)

---

## 10. Night Light (Hyprland only)
**Blue-light filter** via `hyprsunset` daemon:
- **Modes**: Off, Permanent, Schedule (day/night temps + times)
- Config: `~/.config/hypr/hyprsunset.conf` (profile blocks)
- Live IPC: `hyprctl hyprsunset temperature <N>` / `identity`
- **Any config change restarts daemon** (config only read at startup)
- Autostart via `o.launch_on_start("hyprsunset")` in `autostart.lua`
- Foreign profiles (e.g., Omarchy default) commented out when active

---

## 11. Processes (NEW)
**Memory process viewer & cache cleaner**:
- **Table**: PID, Name, RSS (GB), %MEM, Command (sortable, filterable)
- **Swap info**: used/total/free + percentage
- **Clean RAM button**: drops caches (`echo 3 > /proc/sys/vm/drop_caches`)
- **Compact memory option**: also runs `compact_memory` (may stall briefly)
- **Safe**: only frees cached pages (pagecache, dentries, inodes), not app memory
- Accessible from Dashboard RAM card + Ctrl+K search

---

## 12. Alerts
**Desktop notifications** for:
- CPU hot (configurable threshold)
- Battery low (configurable 5–50 %, only while unplugged, once per discharge)
- Stability mode off
- Crash detected
- **Per-user delivery** (finds all logged-in sessions)
- **Test button** — sends test notification
- **Backends**: `notify-send` (libnotify), GNOME/KDE native, mako/dunst/swaync

---

## 13. Profiles & Backup
- **Built-in profiles**: Stability, Quiet, Balanced, Performance, Gaming, Factory defaults
- **Save current** as named profile (optional: include fans)
- **Apply** profile — sets all settings + fan mode + charge limit
- **Boot profile** — apply at startup
- **Export/Import** — full settings backup (JSON)
- **Factory reset** — everything to first-boot state (optionally delete profiles)

---

## 14. History & Black Box
**Charts** from black box recorder (2s samples → 1min aggregates):
- **Ranges**: 6h, 24h, 7d, 30d, 90d
- **Metrics**: CPU temp/usage, GPU temp, battery power, fan RPM, AC, Stability
- **Crash markers** on timeline
- **Crash detail** — last 2 minutes before crash (temp peaks, power, state)

---

## 15. Repair Report
**PDF evidence for warranty/service center**:
- **Period**: last 30 days (configurable)
- **Includes**: crash history, black box summaries, temperature peaks, uptime
- **Exclude boots** from report
- **Custom symptoms** text field
- **Warranty info** — start/end date, territory, note (stored locally)

---

## 16. Crash Diagnostics
**Stress tests** via `crashdiag/crashdiag.sh`:
- **Tests**: idle, cpu, ram, gpu, disk, all (1-120 min)
- **Area marks** — 10 zones (1-9, 0) sent via stdin
- **Logs** — per-test with marks, kernel log tail
- **Results** — survived/failed with timestamps
- **Report** — full diagnostic dump (journalctl, dmesg, hw info)

---

## 17. System & Warranty
- **Device info**: model, vendor, serial, BIOS, CPU, kernel, uptime
- **CPU driver/governor** (amd_pstate, intel_pstate, etc.)
- **GPU state** (active/suspended)
- **Conflicting tools** warning (asusd, TLP, etc.)
- **Warranty tracker**: start/end date, territory, notes
- **Feature availability** badges (fan curves, diagnostics, GPU mode switch)

---

## 18. Docker
- **Daemon**: *Now* — Start / Stop; *On boot* — "Start at boot" switch (`systemctl enable/disable docker docker.socket`, OpenRC `rc-update`)
- **Containers**: grouped by app (Docker Compose project) in collapsible sections with Start/Restart/Stop-all per app, plus a flat "All" view; start/stop/restart/pause/remove, per-container **Auto-start** switch (restart policy `unless-stopped`/`no`), detail drawer (config, network, storage, limits, logs, exec)
- **Resources**: live CPU/memory/net/disk (polled only while this tab is open)
- **Images / Networks / Volumes**: list, pull/create, remove
- **System**: disk usage and prune

## 19. Omo Agent
Sets up Omo Agent (a local LLM engine) with the public installer
[ahmad-el-abdallah/omo-agent](https://github.com/ahmad-el-abdallah/omo-agent).
- **Status badges**: NVIDIA driver, CUDA toolkit (`/opt/cuda/bin/nvcc`), engine built, default model, Omo Agent app, running now
- **Models**: every model in `~/omo-models` (the folder the installer imports into and the Omo Agent window's picker lists), with
  the picker's name (`omega_gguf.name` in its `config.json`), its size, a **default** badge (the window's `model` in
  `~/.config/omo-agent/config.json`) and a **running now** badge (from `/tmp/omega-serve-<port>.pid`, `<pid> <model>`, checked
  against `/proc/<pid>/cmdline` holding `serve` or `web`; it follows a switch in the window's picker). **Make default** rewrites
  only that config's `model` (atomically, other keys kept, owned by your user) and only to one of the listed folders; it applies
  the next time the window starts.
- **Set up / repair**: opens the installer **in a terminal in your desktop session** (`xdg-terminal-exec`, as your user, not root), so
  the sudo password prompt works. Options: which model to download (`install.sh --model`: **Fast** IQ2_XS 24 GB, about 31 tok/s on
  this laptop, default; **Quality** IQ3_S 31 GB, about 11 tok/s; **Both** 44 GB, one 11.5 GB file shared; **No model**), shown with
  a table of the differences, and CPU only.
  Progress comes from `~/.local/share/omo-agent/setup.status` (`running|ok|failed`) and `install.log`, polled every 2 s.
  A `running` status older than 6 h counts as a leftover. Uses the local `~/omo-agent` (or `~/Documents/omo-agent`),
  else downloads the installer from GitHub.
- **Open Omo Agent**: starts `~/.local/bin/omo-agent` in your session
- API: `GET /api/omega-agent`, `POST /api/omega-agent/setup` (`{variant, cpu}`: `variant` one of `none|fast|quality|both`, `cpu` a boolean;
  the older `{model: bool}` still means fast/none), `POST /api/omega-agent/default` (`{path}` of a listed model), `POST /api/omega-agent/open`.
  Set up needs an installer that knows `--model` (Omo Agent): the local checkout, else the one on GitHub.

---

## 20. Agents Panel
Customizes the panel that opens from the **Agents icon in the Omarchy top bar** (usage limits per AI agent).
Changes apply to the panel right away, with no shell restart.
- **Size and spacing**: row text size, percentage size and bold, usage-bar thickness, space between lines
- **What each line shows**: the percentage (always visible, no hovering), the time left, and an optional percentage next to the bar icon
- **Colors and warning**: warning level (50-100%, default 90%) and colors for the bar, percentage and warning; empty = theme default
- **Refresh interval** and **which agents are shown**
- **Preview** of a usage line with the current values; **Reset looks** puts every appearance option back to its default

It controls the user's own copy of the widget (`<user>.agents`, made with `omarchy plugin clone omarchy.agents`);
Omarchy's built-in widget has no options, so the page says so when that one is on the bar. Options are stored in the
widget's entry in `~/.config/omarchy/shell.json`. The root backend never writes that file: each change runs
`omarchy bar set <widget> <key> <json> --json` as the desktop user (`agents_panel.py`, whitelist + ranges).
A reset writes JSON `null`, which the panel reads as "use the default".

## Search (Ctrl+K)

Searches across:
- **Pages** — by name, keywords
- **Settings** — by label, help, keywords, choices
- **Actions** — Stability on/off, profile apply, fan mode, charge full, clean RAM, etc.