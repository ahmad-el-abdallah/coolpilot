# Conventions

## Code Style

### Python (Backend)
- **Type hints**: Full annotations, `from __future__ import annotations`
- **Dataclasses**: For settings, process info, etc.
- **Error classes**: one per feature, next to the code that raises it (`SettingError`, `FanError`, `MonitorError`, `ChargeLimitError`, `DockerError`, …) — all inherit from `ValueError` or `RuntimeError`
- **No external deps** in `cli.py` (stdlib only)

### TypeScript (Frontend)
- **Strict mode**: `tsconfig.json` with `strict: true`
- **No CSS framework**: All styles in `src/styles.css`
- **No router library**: Manual hash-based routing in `src/app/` (`App.tsx`, `pages.tsx`)
- **No state management**: Plain React hooks + direct API calls
- **API types**: Mirror the backend. Types used by several features are in `src/shared/api/types.ts`, the others in the feature's `types.ts`

### CSS
- Single file: `src/styles.css`
- CSS custom properties for colors (`--bg`, `--panel`, `--accent`, `--orange`, `--green`, `--blue`, `--purple`, `--red`, `--warn`)
- Dark mode only (with `prefers-color-scheme: light` override)
- Utility classes: `.btn`, `.btn-sm`, `.card`, `.stat`, `.badge`, `.banner`, `.row`, `.stats`, `.grid4`

## Testing

### Backend Tests
- **Fake sysfs tree** under `backend/tests/` — safe anywhere, no root, no hardware
- `conftest.py` creates temp sysfs with ASUS-like structure
- One file per feature, `test_<feature>.py`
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
- Dependencies: `flask>=3.0`, `waitress>=3.0`; the installer also adds `docker>=7.0` (without it the Docker page uses the `docker` command)

### Installer
- Auto-detects systemd vs OpenRC
- Installs matching units/scripts + udev rule
- Generates token if missing
- Builds UI if Node 20.19+/22.12+ available, else uses prebuilt

## Project Structure

The folder tree is in the [README](../README.md#project-structure), and every file is listed in
[development.md](development.md#project-layout).

- **Backend**: a route reads the request and answers; the work is done in `hw/`, `desktop/`, `tuning/`, `monitoring/` or
  `docker_engine/`. Those folders never import from `routes/`.
- **Frontend**: a feature never imports from another feature. What two features need goes in `shared/`.
- **New page**: add its component in `features/<area>/` and one entry in `app/pages.tsx` (id, label, icon, search keywords),
  then its id to a section in `NAV_SECTIONS`.
- **New API area**: add a file with a `bp` blueprint in `routes/` and register it in `app.py`.

## Naming

The naming rules for files, components and tests are in the [README](../README.md#naming-rules). Besides those:

- **Settings keys**: snake_case (`cpu_max_mhz`, `gpu_dynamic_boost`)
- **API paths**: `/api/settings/<key>`, `/api/fans/<n>`, `/api/processes`
- **Config files**: JSON in `/etc/coolpilot/`
- **Database**: SQLite at `/var/lib/coolpilot/blackbox.db`
- **Never renamed**: API URLs, page ids, `COOLPILOT_*` variables, saved JSON keys, database columns, and the UI's
  `localStorage` keys (`docker.view`, `docker.collapsed`)
- **Omo Agent**: `omo` in our own code. `omega` stays where something outside depends on it: `/api/omega-agent`,
  the page id `omega-agent`, `COOLPILOT_OMEGA_HOME`, and the engine's own names (`omega_gguf`, `/tmp/omega-serve-<port>.pid`)

## Git

- Commit `frontend/dist/` — it's the deployable UI
- `uv.lock` committed for reproducible backend deps
- Other generated files are never committed (`.gitignore`: `__pycache__`, `.venv`, `node_modules`, `*.tsbuildinfo`, `wipe/build`)
