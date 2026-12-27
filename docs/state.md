# State & Data Files

## Config Directory: `/etc/coolpilot/`

| File | Purpose |
|---|---|
| `config.json` | Current settings (fan_mode, charge_limit_boot, boot_profile, active_profile, stability_on, etc.) |
| `profiles.json` | User-saved profiles (name, description, settings, fans, created timestamp) |
| `stability.json` | Stability mode config (only user changes stored; recommended values in code) |
| `token` | not used by this version (the socket checks who is calling); kept so going back to the Python version works |

A change that can't be saved (full or read-only disk) still reaches the hardware, but its call answers 500 and says it won't last
(`config::takeFailure()`, asked once per call in `api.cpp`). Calls that only read never fail for this; the journal has every failed save.

### config.json Example
```json
{
  "fan_mode": "custom",
  "fan_custom": {"1": {"custom": true, "points": [...]}, "2": {...}},
  "charge_limit_boot": 80,
  "boot_profile": "Balanced",
  "active_profile": "Performance",
  "stability_on": false,
  "nightlight": {"mode": "schedule", "day_temp": 6500, ...},
  "keyboard_rgb": {"mode": "static", "rgb": [255,255,255], "speed": 0},
  "warranty": {"start": "2024-01-15", "end": "2027-01-15", ...},
  "displays": {"main": "eDP-1", "layouts": {"<connected monitors>": [...]}, "extended": {"<connected monitors>": [...]}}
}
```

### stability.json Example
```json
{
  "items": {
    "cpu_boost": {"enabled": true, "value": false},
    "cpu_max_mhz": {"enabled": true, "value": 3000},
    "ppt_pl1": {"enabled": true, "value": 35}
  },
  "fans": {"enabled": true, "preset": "stability"}
}
```

## Left by older versions

Versions up to 2026-12-27 recorded a history. Nothing reads or writes these any more, and nothing deletes them:

- `/var/lib/coolpilot/blackbox.db`, and the crash-test logs in `~/crashdiag/logs`
- in `config.json`: `blackbox`, `crash_seen`, `crash_alerted`, `report_excluded`, `report_symptoms`, and `alerts.items.crash`
