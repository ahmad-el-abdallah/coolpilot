# Conventions

## Code Style

### Python (Backend)
- **Type hints**: Full annotations, `from __future__ import annotations`
- **Dataclasses**: For settings, process info, etc.
- **Error classes**: `SettingError`, `FanError`, `KeyboardError`, `PointerError`, `MonitorError`, `WorkspaceError`, `NightLightError`, `BatteryError`, `DiagError`, `BackupError` — all inherit from `ValueError` or `RuntimeError`
- **No external deps** in `cli.py` (stdlib only)

### TypeScript (Frontend)
- **Strict mode**: `tsconfig.json` with `strict: true`
- **No CSS framework**: All styles in `src/styles.css`
- **No router library**: Manual hash-based routing in `App.tsx`
- **No state management**: Plain React hooks + direct API calls
- **API types**: Mirror backend in `src/api.ts`

### CSS
- Single file: `src/styles.css`
- CSS custom properties for colors (`--bg`, `--panel`, `--accent`, `--orange`, `--green`, `--blue`, `--purple`, `--red`, `--warn`)
- Dark mode only (with `prefers-color-scheme: light` override)
- Utility classes: `.btn`, `.btn-sm`, `.card`, `.stat`, `.badge`, `.banner`, `.row`, `.stats`, `.grid4`

## Testing

### Backend Tests
- **Fake sysfs tree** under `backend/tests/` — safe anywhere, no root, no hardware
- `conftest.py` creates temp sysfs with ASUS-like structure
- Run: `cd backend && uv run pytest`

### Frontend
- Type-check: `npm run lint` (runs `tsc -b --noEmit`)
- Build: `npm run build` (outputs to `dist/`, committed)

## Build & Deploy

### Frontend
- Prebuilt `dist/` committed to repo
- Install needs no Node: `sudo ./install.sh` copies `dist/`
- Dev with hot reload: `VITE_COOLPILOT_TOKEN=... npm run dev`

### Backend
- Python 3.9–3.14 tested
- Venv at `/opt/coolpilot/venv/` created by installer
- Dependencies: `flask>=3.0`, `waitress>=3.0`

### Installer
- Auto-detects systemd vs OpenRC
- Installs matching units/scripts + udev rule
- Generates token if missing
- Builds UI if Node 20.19+/22.12+ available, else uses prebuilt

## Project Structure

```
coolpilot/
├── backend/
│   ├── coolpilot/           # Flask app
│   │   ├── hw/              # Hardware abstraction
│   │   └── tests/           # Fake sysfs + pytest
│   └── uv.lock / pyproject.toml
├── frontend/
│   ├── src/                 # React + TS
│   │   ├── pages/ (17)      # One component per page
│   │   ├── components/ (11) # Reusable UI
│   │   └── hooks.ts         # Shared hooks
│   ├── dist/                # Committed prebuilt UI
│   └── package.json
├── systemd/                 # 4 units + 1 udev rule
├── openrc/                  # 4 scripts + 1 udev + sleep hook
├── crashdiag/               # Standalone crash test script
├── ci/                      # Dockerfiles + distro test script
├── docs/                    # Documentation
├── install.sh / uninstall.sh
└── CLAUDE.md                # This file (quick reference)
```

## Naming

- **Settings keys**: snake_case (`cpu_max_mhz`, `gpu_dynamic_boost`)
- **API paths**: `/api/settings/<key>`, `/api/fans/<n>`, `/api/processes`
- **Config files**: JSON in `/etc/coolpilot/`
- **Database**: SQLite at `/var/lib/coolpilot/blackbox.db`

## Git

- Commit `frontend/dist/` — it's the deployable UI
- `uv.lock` committed for reproducible backend deps
- No generated files in `.gitignore` except `__pycache__`, `.venv`, `node_modules`