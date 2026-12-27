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

These features reach into the user's desktop session via D-Bus / compositor socket (`service/src/desktop/session.cpp`):

- **Touchpad/mouse sensitivity** — `service/src/desktop/pointer.cpp` (Hyprland, Sway, GNOME, KDE, X11)
- **Monitor arrangement** — `service/src/displays/monitors.cpp` with one file per desktop (`hyprlanddisplays.cpp`, `swaydisplays.cpp`, `gnomedisplays.cpp`, `kdedisplays.cpp`, `x11displays.cpp`): Hyprland (`hyprctl` + config block), Sway (`swaymsg` + config block), GNOME (`org.gnome.Mutter.DisplayConfig` over D-Bus), KDE Plasma (`kscreen-doctor`), X11 (`xrandr`)
- **Workspaces** — `service/src/desktop/workspaces.cpp` (Hyprland only, live `hyprctl dispatch`)
- **Night light** — `service/src/desktop/nightlight.cpp` (hyprsunset daemon + config)

Processes (`service/src/processes.cpp`) need neither: they are read from `/proc/*/status`, and caches are dropped via `/proc/sys/vm/drop_caches`.

## Whitelisted Settings (`service/src/hardware/settings.cpp`)

Every writable setting is defined once with:
- `key`, `label`, `group` (power/cpu/gpu/battery/display)
- `kind`: `choice` | `int` | `bool`
- `paths()`: callable returning sysfs paths to write
- `choices()`: for choice types
- `min()`, `max()`: live firmware ranges (change on battery vs AC)
- `validate()`: checks value against range/choices
- `to_raw`/`from_raw`: UI ↔ sysfs conversion (e.g., MHz ↔ kHz)
- `inverted`: for Intel `no_turbo` (1 = off)

Example (`service/src/hardware/settings.cpp`, shortened):
```cpp
{"cpu_max_mhz", "Max CPU frequency", "cpu", Kind::Int, "MHz",
 /*paths*/ [] { return cpuPolicies("scaling_max_freq"); },
 /*min*/   [] { return minFreqKhz() / 1000; },
 /*max*/   [] { return maxFreqKhz() / 1000; },
 /*toRaw*/ [](double mhz) { return QString::number(qint64(mhz) * 1000); },
 /*fromRaw*/ [](const QString &raw) { return raw.toLongLong() / 1000.0; }},
```

## Firmware Range Validation

Ranges change dynamically:
- On battery: GPU Dynamic Boost = 0W, CPU PL1/PL2/PL3 reduced
- App clamps values to live range, shows 🔒 for locked settings instead of failing

## Desktop Session Access

`service/src/desktop/session.cpp` finds the logged-in users under `/run/user` and starts the desktop's own programs as that user with
`XDG_RUNTIME_DIR`, `DBUS_SESSION_BUS_ADDRESS` (`unix:path=<rundir>/bus`), `HOME` and a fixed `PATH`; the service's own environment is
never passed on. Used by alert delivery (notifications) and by everything in `monitors.cpp`, `pointer.cpp`, `nightlight.cpp` and the
workspaces calls. Files in the user's home are written with `userfiles.*` (the user's own file rights, so nothing ends up owned by root).
