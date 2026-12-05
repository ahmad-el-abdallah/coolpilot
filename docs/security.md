# Security Model

## Network

- **Listen address**: 127.0.0.1:8787 only (Waitress)
- **No external exposure** — binds to localhost only

## Authentication

- **Token-based**: Every `/api` request requires `X-CoolPilot-Token` header
- **Token generation**: 32-char URL-safe, created at install into `/etc/coolpilot/token` (mode 0600)
- **Token injection**: Frontend page includes `<meta name="coolpilot-token" content="...">` for browser access
- **CLI reads token** from the served HTML page (any local process can read it, web pages cannot)

## Host Header Check (DNS Rebinding Protection)

```python
# security.py
def install(app, token):
    @app.before_request
    def check_host():
        host = request.headers.get("Host", "")
        if not (host.startswith("127.0.0.1:") or host.startswith("localhost:")):
            return jsonify({"error": "forbidden"}), 403
```

Rejects requests with non-localhost Host headers.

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