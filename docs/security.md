# Security Model

## Network

- **Listen address**: 127.0.0.1:8787 only (Waitress)
- **No external exposure** — binds to localhost only

## Authentication

- **Token-based**: Every `/api` request requires `X-CoolPilot-Token` header
- **Token generation**: 32 random bytes, URL-safe, created at install into `/etc/coolpilot/token` (mode 0600)
- **Token injection**: Frontend page includes `<meta name="coolpilot-token" content="...">` for browser access
- **CLI reads token** from the served HTML page (any local process can read it, web pages cannot)

## The CoolPilot window

`app_window.py` runs as the desktop user, never root, and loads the same page with the same token as a browser. It only
shows the panel's own address: any other link opens in the user's browser. `identify_window.py` (the numbers of the Displays page)
runs the same way.

## Host Header Check (DNS Rebinding Protection)

```python
# security.py (shortened)
def install(app, token):
    hosts = allowed_hosts()  # 127.0.0.1:8787, localhost:8787 and COOLPILOT_EXTRA_HOSTS

    @app.before_request
    def _guard():
        if request.host not in hosts:
            abort(403, "host not allowed")
```

Rejects requests with any other Host header. The check is on the whole app, so it covers every blueprint in `routes/`.

## Wipe files runs as the desktop user

The service is root, so the **Wipe files** page never wipes from it. `wipe_files.py` starts `coolpilot-wipe worker` as the
logged-in desktop user (uid from `/run/user`, no extra groups), so a wipe can only remove what that user could delete, and
the "system folder / home folder" refusals use that user's own home. The helper refuses to run as root. The API can only add
paths to a *review list* and then wipe that list: the wipe compares each file with how it looked at review (device, inode)
and keeps anything that changed. Free space can only be wiped on a drive the helper itself lists. Any local process that can
read the token can still use the page, as with every other page: it can delete what the desktop user can.

The **Trash** list is read by the helper, never by the root service. The uid it uses is the helper's own `getuid()`, never
one the page sends. `.Trash-<uid>` and `.Trash/<uid>` are used only when they are real folders (not links) owned by that
uid (`.Trash` also needs the sticky bit); other users' trash folders are never listed or opened. Records are read with
`O_NOFOLLOW` and an 8 KiB cap, only local `/dev/` drives are searched, and a trash record is wiped only after its item is
gone and only if it is still the file that was reviewed. See `docs/pages.md` §20 for the `$RECYCLE.BIN` rule.

**Find deleted files** only reads: the helper starts `fls` and `icat` (The Sleuth Kit) as the desktop user with no shell,
on a path that must be an absolute regular file or block device, and only inode numbers that `fls` printed are passed on.
It can't read a raw drive unless the user already could.

## Files in the user's home

The service is root and writes in the desktop user's home (`~/.config/hypr/input.lua`, `hyprsunset.conf`, `autostart.lua`, `monitors.lua`, the Sway
config). A user could make one of those a link to a file only root can touch, so every read, write and copy there runs **with the user's own file
rights** (`setfsuid` / `setfsgid`, for that thread and for the length of the call; the C++ service also drops root's extra groups, the Python one
can't because its threads share them). The kernel then refuses what the user couldn't do, a link to the user's own files (dotfiles kept in a git
folder) works, and what is created belongs to the user. `desktop/user_files.py` and `service/src/userfiles.*` are the only way into the home.
**Not tested** (the tests don't run as root): that the rights really drop, and that a link to a root-only file or folder is refused.

## Sysfs Write Whitelist

Only explicitly defined settings in `hw/sysfs.py::SETTINGS` can be written:
- Each setting has a fixed key — no path traversal possible
- Writes validated against **live firmware min/max** (change on battery vs AC)
- `SettingError` raised for out-of-range or unavailable

```python
# sysfs.py
def set_setting(key: str, value) -> dict:
    s = SETTINGS.get(key)
    if s is None:
        raise SettingError(f"unknown setting '{key}'")
    s.set(value)  # validates, then writes to all paths
    return s.describe()
```

## Threat Model

| Threat | Mitigation |
|---|---|
| Remote access | Binds 127.0.0.1 only |
| DNS rebinding | Host header check |
| CSRF | Token in header (not cookie), same-origin policy |
| Arbitrary sysfs writes | Whitelist-only, range-validated |
| Token theft | Local-only (page meta tag, CLI scrapes page) |

## Trust Assumptions

- Trusts the local machine — any local process can read the token from the page
- Does not protect against local users (single-user laptop assumption)
- Runs as root for hardware access; token gates API access
