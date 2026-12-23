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

```python
# tuning/fan_mode.py
def enforce() -> dict:
    spec, _ = desired()  # considers stability mode, config, custom
    return profiles.apply_fans(spec)
```

## 3. Keyboard RGB is Write-Only

`kbd_rgb_mode` sysfs node is 0600 (-w-------), cannot be read back even as root.

**Solution**: CoolPilot remembers last value set and replays at boot/resume via `keyboard_rgb.enforce()`.

```python
# hw/keyboard_rgb.py
def set(mode, rgb, speed, _save=True):
    sysfs.write(_rgb_file(), f"1 {mode_n} {r} {g} {b} {speed}")
    if _save:
        config_store.update_config(keyboard_rgb={"mode": mode, "rgb": list(rgb), "speed": speed})

def enforce() -> dict:
    saved = config_store.config().get("keyboard_rgb")
    set(saved["mode"], tuple(saved["rgb"]), saved["speed"], _save=False)
```

## 4. Hyprsunset Config Only at Startup

hyprsunset daemon reads `~/.config/hypr/hyprsunset.conf` **once at launch**. Changing file while running does nothing.

**Solution**: CoolPilot kills + restarts daemon on **any** config change (even temperature tweak).

```python
# desktop/night_light.py set_mode() (shortened)
changed = _write_conf(uid, merged)
if changed and was_running:
    _kill_daemon(uid)
_ensure_daemon(uid, rundir)
_push(uid, rundir, _active_target(merged))
```

"Off" mode pushes `identity` then kills daemon.

## 5. Hyprland Monitor `disabled` Field Required

```lua
-- CORRECT
hl.monitor({ output = "HDMI-A-1", disabled = true })

-- WRONG (rejected by Lua binding)
hl.monitor({ output = "HDMI-A-1", mode = "disable" })
```

Hyprland remembers disabled state across calls that omit the field. Re-enabling needs explicit `disabled = false`.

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

```python
# tuning/profiles.py resolve()
if lo is not None and hi is not None and lo == hi:
    raise Skip(f"fixed at {lo}{s.unit} by firmware {power_source()}")
```

## 8. Crash Detection Without journald (OpenRC)

On OpenRC (no systemd-journald), crash history falls back to black box:

- `shutdowns` table records clean shutdowns via SIGTERM handler
- Boot with no `shutdowns` entry (and not current boot) = crash

```python
# monitoring/crash_diagnostics.py
if not shutil.which("journalctl"):
    from . import blackbox
    return blackbox.boots_from_samples(limit)
```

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


## Known bugs

Not fixed yet. All but the last were reproduced; the last was only read in the code.

| Where | What happens |
|---|---|
| Docker → container → **Logs** | Always fails: the Docker SDK rejects the empty `since` / `until` the backend passes on (`get_container_logs`) |
| Docker → container → **Exec** | Always fails: `exec_create()` has no `detach` argument (`exec_in_container`) |
| Docker → container → **Limits**, CPU | Fails: `update_container()` has no `nano_cpus` (nor `oom_score_adj`, `oom_kill_disable`). Memory and restart policy work |
| Docker without the Python SDK | Removing a container runs `docker remove`, which isn't a command. The installer always adds the SDK, but `pyproject.toml` doesn't, so tests and dev copies run without it |
| Docker API | The stop timeout sent in the body is ignored (always 10 s). `/api/docker/available` answers 500 when neither the SDK nor the `docker` command exists |
| Reset everything to default | `charge_limit_boot` stays in `config.json`, so the old charge limit comes back at the next boot |
| Settings export | Leaves out `charge_limit_boot`, `keyboard_rgb` and `nightlight` |
| Fans page | Choosing Performance shows "Stability fan curve on". `coolpilot fans` has no `performance` |
| Crash history without journald (OpenRC) | After the `coolpilot` service is restarted, a freeze later in that session is listed as a clean stop |
| API input | A `limit` / `tail` that isn't a number, or a JSON body that isn't an object, answers 500 instead of 400 |
| Monitors, night light, pointer speed | Files and `.bak` copies created in the user's `~/.config` belong to root (`gpu_mode.py` does hand them to the user) |
