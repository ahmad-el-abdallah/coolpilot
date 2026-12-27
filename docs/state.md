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
  "blackbox": true,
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

## Data Directory: `/var/lib/coolpilot/`

| File | Purpose |
|---|---|
| `blackbox.db` | SQLite database (WAL mode, synchronous=FULL) |

### blackbox.db Schema

```sql
-- Raw 2-second readings (3 days)
CREATE TABLE samples (
  ts REAL, boot TEXT, cpu_temp REAL, cpu_mhz REAL, cpu_usage REAL,
  load1 REAL, gpu_temp REAL, gpu_w REAL, gpu_state TEXT,
  ssd_temp REAL, ram_temp REAL, fan1 INTEGER, fan2 INTEGER,
  bat_w REAL, bat_v REAL, bat_pct INTEGER, ac INTEGER,
  profile TEXT, stability INTEGER
);

-- Per-minute aggregates (1 year)
CREATE TABLE minutes (
  ts INTEGER, boot TEXT, n INTEGER,
  cpu_temp REAL, cpu_temp_max REAL, gpu_temp REAL, gpu_temp_max REAL,
  cpu_usage REAL, bat_w REAL, fan REAL, ac INTEGER, stability INTEGER, profile TEXT,
  PRIMARY KEY (ts, boot)
);

-- Crash captures (permanent)
CREATE TABLE crashes (
  boot TEXT PRIMARY KEY, start REAL, end REAL, samples TEXT  -- JSON
);

-- Clean shutdown markers (for crash detection on OpenRC)
CREATE TABLE shutdowns (
  boot TEXT PRIMARY KEY, ts REAL
);
```

### Retention Policy
- **Raw samples**: 3 days (`SAMPLE_DAYS = 3`)
- **Minute aggregates**: 1 year (`MINUTE_DAYS = 365`)
- **Crash captures**: Permanent (last 2 minutes before crash, `CRASH_WINDOW = 120s`)

### Crash Detection

- **systemd**: Uses `journalctl --list-boots` + scans last 80 lines for shutdown messages
- **OpenRC (no journald)**: Falls back to `blackbox.cpp` — boot with no entry in `shutdowns` table = crash

### Shutdown Handler

`service/src/records/blackbox.cpp` installs a SIGTERM/SIGINT handler that writes the boot into the `shutdowns` table and ends the program.

Every init system sends SIGTERM before a real shutdown/reboot. Restarting the service sends it too, so
the start of the service first removes the marker of the running boot: a freeze after a restart still counts.
