# Critical Gotchas

## 1. Firmware Reload on Mode Change

**Problem**: When `platform_profile` changes (Fn+F5, another tool, udev event), ASUS firmware reloads its own fan curves and power limits — wiping CoolPilot's settings.

**Solution**: `coolpilot-resume` service fires on every `SUBSYSTEM=="platform-profile"` udev change event to re-apply. Kernel only emits when value *actually* changes → same-value re-applies don't loop.

```bash
# udev rule (systemd/90-coolpilot.rules, openrc/90-coolpilot.rules)
SUBSYSTEM=="platform-profile", ACTION=="change", RUN+="/usr/bin/systemctl start --no-block coolpilot-resume.service"
```

## 2. Fan Mode Persistence

Four modes stored in `config.json`:
- `default` — factory firmware curves (pwm_enable=2)
- `stability` — anti-freeze curve (pwm_enable=1, stability preset)
- `performance` — faster curve for long heavy loads (pwm_enable=1, performance preset)
- `custom` — user-defined curves (pwm_enable=1, custom points)

Re-applied at: boot, resume, platform-profile change. Stability mode's fan option wins while active.

Code: `fanMode::enforce()` in `service/src/tuning/fanmode.cpp`.

## 3. Keyboard RGB is Write-Only

`kbd_rgb_mode` sysfs node is 0600 (-w-------), cannot be read back even as root.

**Solution**: CoolPilot remembers last value set and replays it at boot and resume.

Code: `keyboard::set()` and `keyboard::enforce()` in `service/src/hardware/keyboard.cpp`.

## 4. Hyprsunset Config Only at Startup

hyprsunset daemon reads `~/.config/hypr/hyprsunset.conf` **once at launch**. Changing file while running does nothing.

**Solution**: CoolPilot kills + restarts daemon on **any** config change (even temperature tweak).

Code: `nightLight::setMode()` in `service/src/desktop/nightlight.cpp`.

"Off" mode pushes `identity` then kills daemon.

## 5. Hyprland Monitor `disabled` Field Required

```lua
-- CORRECT
hl.monitor({ output = "HDMI-A-1", disabled = true })

-- WRONG (rejected by Lua binding)
hl.monitor({ output = "HDMI-A-1", mode = "disable" })
```

Hyprland remembers disabled state across calls that omit the field. Re-enabling needs explicit `disabled = false`.

## 5b. Monitor arrangement: positions, mirrors, Omarchy

- **Positions count scaled pixels.** A 1920-pixel screen at 125% is 1536 wide. Counting it as 1920 leaves a hole that the mouse
  can't cross, so the second display looks unreachable. `displayLayout::tidy()` closes holes and overlaps before every apply.
- **`mirrorOf` in `hyprctl -j monitors all` is the other monitor's id** (`"1"`), but the config wants its name.
- **Say the scale of a mirror too**, or Hyprland picks one by itself (2 on a 1080p screen).
- **Scales have to divide the screen into whole pixels** (in steps of 1/120): 1.75 on 1080p silently becomes 1.6667.
- **Omarchy's display panel and shortcuts load after `monitors.lua` and win.** Applying from CoolPilot drops their saved choice for
  the connected monitors (`~/.local/state/omarchy/monitors/settings`, `toggles/hypr/internal-monitor-{disable,mirror}.lua`), so
  the last one used counts.
- **`kscreen-doctor` exits with 0 when Plasma refuses**: look for "failed" in what it prints.
- **Sway counts rotation clockwise**, the others counterclockwise.
- **Unverified**: the older `hyprland.conf` format. Hyprland 0.57 only reads Lua, so there was nothing to try it on.

## 6. Hyprland Workspace Dispatch Uses Lua Expressions

```python
# CORRECT (Omarchy's style)
hl.dsp.focus({workspace="3"})
hl.dsp.window.move({workspace="5", follow=false, window="address:0x..."})

# WRONG (classic comma-separated form)
hyprctl dispatch workspace 3
```

## 7. Battery-On Limits

Firmware reduces limits on battery:
- GPU Dynamic Boost = 0W (locked, shows 🔒)
- CPU PL1/PL2/PL3 reduced

**Solution**: App clamps values to live range, shows 🔒 instead of failing.

Code: `profiles::resolve()` in `service/src/tuning/profiles.cpp`.

## 8. GPU readings must not wake the card

Asking `nvidia-smi` wakes a sleeping NVIDIA card, which then uses power for nothing. `gpu::snapshot()` looks at `power/runtime_status` first and
leaves a suspended card alone. The status bar asks every few seconds, so its temperature is at most 30 s old (`gpu::recentTemp()`) instead of
starting `nvidia-smi` each time.

Code: `service/src/hardware/gpu.cpp`.

## 9. Conflicting Tools

These silently undo CoolPilot's changes:
- `asusctl`/`asusd` — manages performance mode, fan curves, charge limit
- `tlp` — manages CPU boost, EPP, charge thresholds
- `auto-cpufreq` — manages CPU boost and frequency
- `tuned` — manages CPU and power profiles
- `laptop-mode-tools` — manages CPU and power settings

**Solution**: Installer warns when detected. Use one tool only.

```bash
# Check
systemctl is-active asusd tlp auto-cpufreq tuned laptop-mode
```


## 10. Docker daemon: start/stop vs enable/disable

*Start/Stop* act now; *Enable/Disable* only control start-at-boot. CoolPilot always handles
`docker.socket` together with `docker.service`: left enabled, any `docker` call after boot
re-activates the daemon; left running, stopping the service is undone immediately.
Per-container "Auto-start" is a Docker restart policy and only takes effect when the daemon starts.


## 11. Omarchy has its own fixed 10% battery popup

The "Time to recharge!" popup at 10% comes from the Omarchy shell
(`/usr/share/omarchy/shell/plugins/services/battery/Service.qml`, `batteryThreshold: 10`), not
from CoolPilot, and can't be changed from the app. Use CoolPilot's **Battery low** alert
(Alerts page) to pick your own level. To change or remove Omarchy's one yourself (reverts on the
next Omarchy update):

```bash
sudo sed -i 's/batteryThreshold: 10/batteryThreshold: 5/' /usr/share/omarchy/shell/plugins/services/battery/Service.qml
omarchy restart shell
```


## CoolPilot window (`window/`)

- **It follows the Omarchy theme live** (`theme.*` watches the theme folder and Hyprland's events); keep every colour from `theme`, never a literal one.
- **Nothing is asked while the window can't be seen**: every `Poller` and timer is tied to the window being visible. A new page that polls
  must use `Poller`, or the window keeps the service and the CPU busy while hidden.
- **A Wayland window can't raise itself**, so opening CoolPilot again asks Hyprland or Sway to focus it (`instance.cpp`).
- **Scrolling is faster than Qt's own**, for the whole window in `main.cpp` (`SCROLL_FACTOR`). A mouse wheel and a touchpad need different ways:
  Qt's lines-per-notch setting does nothing for a touchpad, whose events say how many pixels to move. Hyprland's `scroll_factor` comes on top.
- **A program the window starts must not get the graphics variables the window sets** to stay off the NVIDIA GPU (`__EGL_VENDOR_LIBRARY_FILENAMES`,
  `__GLX_VENDOR_LIBRARY_NAME`): `main.cpp` takes them away after the first frame; `smoke.py` checks it.

## Opening desktop programs

- **A program started by the service belongs to `coolpilot.service`**: restarting CoolPilot closes it, and it doesn't know
  the desktop (`XDG_CURRENT_DESKTOP`, Hyprland's socket). The window starts Vibe and its installer through the user's own systemd
  instead (`window/src/tools/vibe.cpp`), and falls back to a plain start without systemd.

## Known bugs

None at the moment. List here what is found but not fixed yet.
