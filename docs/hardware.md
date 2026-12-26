# Hardware Layer

## Sysfs Mappings

| Setting | Sysfs Path |
|---|---|
| Perf mode | `/sys/firmware/acpi/platform_profile` (`powerprofilesctl` is tried first when present) |
| CPU boost/freq/EPP | `/sys/devices/system/cpu/cpu*/cpufreq/` |
| CPU/GPU power limits | `/sys/class/firmware-attributes/asus-armoury/attributes/` |
| Fan curves | hwmon `pwmN_auto_pointM_{temp,pwm}`, `pwmN_enable` |
| Charge limit | `/sys/class/power_supply/BAT*/charge_control_end_threshold` |
| Keyboard RGB | `/sys/class/leds/asus::kbd_backlight/kbd_rgb_mode` (write-only) |

## Non-Sysfs Hardware Access

These features reach into the user's desktop session via D-Bus / compositor socket (`desktop/session.py`):

- **Touchpad/mouse sensitivity** — `desktop/pointer.py` (Hyprland, Sway, GNOME, KDE, X11)
- **Monitor arrangement** — `desktop/monitors.py` with one module per desktop in `desktop/display_backends/`: Hyprland (`hyprctl` + config block), Sway (`swaymsg` + config block), GNOME (`org.gnome.Mutter.DisplayConfig` over D-Bus), KDE Plasma (`kscreen-doctor`), X11 (`xrandr`)
- **Workspaces** — `desktop/workspaces.py` (Hyprland only, live `hyprctl dispatch`)
- **Night light** — `desktop/night_light.py` (hyprsunset daemon + config)

Processes (`monitoring/processes.py`) need neither: they are read from `/proc/*/status`, and caches are dropped via `/proc/sys/vm/drop_caches`.

## Whitelisted Settings (`hw/sysfs.py::SETTINGS`)

Every writable setting is defined once with:
- `key`, `label`, `group` (power/cpu/gpu/battery/display)
- `kind`: `choice` | `int` | `bool`
- `paths()`: callable returning sysfs paths to write
- `choices()`: for choice types
- `min()`, `max()`: live firmware ranges (change on battery vs AC)
- `validate()`: checks value against range/choices
- `to_raw`/`from_raw`: UI ↔ sysfs conversion (e.g., MHz ↔ kHz)
- `inverted`: for Intel `no_turbo` (1 = off)

Example:
```python
Setting(
    key="cpu_max_mhz",
    label="Max CPU frequency",
    group="cpu",
    kind="int",
    unit="MHz",
    paths=lambda: cpu_policies("scaling_max_freq"),
    min=lambda: (_min_freq_khz() or 400000) // 1000,
    max=lambda: (_max_freq_khz() or 3100000) // 1000,
    to_raw=lambda mhz: str(int(mhz) * 1000),
    from_raw=lambda raw: int(raw) // 1000,
)
```

## Firmware Range Validation

Ranges change dynamically:
- On battery: GPU Dynamic Boost = 0W, CPU PL1/PL2/PL3 reduced
- App clamps values to live range, shows 🔒 for locked settings instead of failing

## Desktop Session Access

```python
# desktop/session.py
def run_as_user(uid: int, rundir: str, cmd: list[str], ...):
    env = {
        "XDG_RUNTIME_DIR": rundir,
        "DBUS_SESSION_BUS_ADDRESS": f"unix:path={rundir}/bus",
        "HOME": home,
        "PATH": "/usr/local/bin:/usr/bin:/bin",
    }
    # runs as user when root (subprocess with user/gid)
```

Used by: `monitoring/alerts.py` (notifications), `wipe_files.py` (the wipe helper) and every module in `desktop/`
