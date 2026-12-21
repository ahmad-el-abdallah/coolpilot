"""Appearance of the Omarchy bar's Agents panel (sizes, parts shown, colors, which agents).

The panel is a user-owned clone of Omarchy's Agents widget (`<user>.agents`, in
~/.config/omarchy/plugins/). It reads its options from its own entry in
~/.config/omarchy/shell.json and picks up a change live, with no shell restart.

This backend runs as root, so it never writes shell.json itself (that would hand the
file to root). Every change goes through `omarchy bar set <widget> <key> <json> --json`,
run as the desktop user in their own session, one key at a time. Only keys listed in
OPTIONS (checked against their range) are ever written; a reset writes JSON null, which
the panel reads as "use the default".
"""
from __future__ import annotations

import json
import os
import re
import threading

from . import diag
from .desktop import run_as_user, sessions

# COOLPILOT_AGENTS_HOME replaces the user's home for the shell.json read (tests).
HOME = os.environ.get("COOLPILOT_AGENTS_HOME") or diag.HOME
SHELL_JSON = os.path.join(HOME, ".config/omarchy/shell.json")
OMARCHY_PATH = os.environ.get("COOLPILOT_OMARCHY_PATH", "/usr/share/omarchy")
OMARCHY = os.path.join(OMARCHY_PATH, "bin/omarchy")  # the service's PATH doesn't include it
# run_as_user starts commands with a bare environment; omarchy's scripts need these two
OMARCHY_ENV = {"OMARCHY_PATH": OMARCHY_PATH,
               "PATH": f"{OMARCHY_PATH}/bin:/usr/local/bin:/usr/bin:/bin"}
STOCK_WIDGET = "omarchy.agents"
WIDGET_RE = re.compile(r"^[A-Za-z0-9_-]+\.agents$")
COLOR_RE = re.compile(r"^#[0-9a-fA-F]{6}$")
TIMEOUT = 10

# kind: int | bool | color. The defaults are what the panel shows when a key is unset.
OPTIONS: list[dict] = [
    {"key": "rowFontSize", "group": "size", "kind": "int", "label": "Row text size",
     "help": "Session / Weekly labels and the time left.", "default": 14, "min": 9, "max": 24, "unit": "px"},
    {"key": "percentFontSize", "group": "size", "kind": "int", "label": "Percentage size",
     "help": "The usage percentage on each line.", "default": 15, "min": 9, "max": 26, "unit": "px"},
    {"key": "percentBold", "group": "size", "kind": "bool", "label": "Bold percentage",
     "help": "Draw the percentage in bold.", "default": True},
    {"key": "meterThickness", "group": "size", "kind": "int", "label": "Usage bar thickness",
     "help": "How tall the bar for each limit is.", "default": 7, "min": 3, "max": 20, "unit": "px"},
    {"key": "rowSpacing", "group": "size", "kind": "int", "label": "Space between lines",
     "help": "Gap between one limit line and the next.", "default": 16, "min": 4, "max": 40, "unit": "px"},
    {"key": "showPercent", "group": "show", "kind": "bool", "label": "Show percentage",
     "help": "The usage percentage on each line, without hovering.", "default": True},
    {"key": "showReset", "group": "show", "kind": "bool", "label": "Show time left",
     "help": "How long until each limit resets.", "default": True},
    {"key": "barPercent", "group": "show", "kind": "bool", "label": "Percentage next to the bar icon",
     "help": "Also show the fullest limit as a number beside the icon in the top bar.", "default": False},
    {"key": "warnPercent", "group": "color", "kind": "int", "label": "Warning level",
     "help": "At or above this usage a line turns the warning color, and the bar icon lights up.",
     "default": 90, "min": 50, "max": 100, "unit": "%"},
    {"key": "barColor", "group": "color", "kind": "color", "label": "Usage bar color",
     "help": "Fill of the usage bars. Empty uses the theme color.", "default": ""},
    {"key": "percentColor", "group": "color", "kind": "color", "label": "Percentage color",
     "help": "Color of the percentage. Empty uses the theme color.", "default": ""},
    {"key": "warnColor", "group": "color", "kind": "color", "label": "Warning color",
     "help": "Color of a line past the warning level. Empty uses the theme's alert color.", "default": ""},
    {"key": "refreshIntervalSec", "group": "agents", "kind": "int", "label": "Refresh interval",
     "help": "How often usage is re-checked in the background.", "default": 900, "min": 30, "max": 3600, "unit": "s"},
]
BY_KEY = {o["key"]: o for o in OPTIONS}

PROVIDERS: dict[str, str] = {
    "claude": "Claude", "codex": "Codex", "grok": "Grok", "kimi": "Kimi", "cursor": "Cursor",
    "grokbot": "Grokbot", "copilot": "Copilot", "muse": "Muse", "agy": "Antigravity", "kimchi": "Kimchi",
    "hermes": "Hermes", "devin": "Devin", "vibe": "Mistral Vibe", "qwen": "Qwen", "opencode": "OpenCode",
    "zai": "Z.ai", "ollama": "Ollama", "minimax": "MiniMax", "openrouter": "OpenRouter",
    "deepseek": "DeepSeek", "fireworks": "Fireworks", "synthetic": "Synthetic", "local": "Local models",
}

_lock = threading.Lock()


class AgentsPanelError(RuntimeError):
    pass


def _layout() -> dict:
    try:
        with open(SHELL_JSON) as f:
            cfg = json.load(f)
    except (OSError, ValueError):
        return {}
    layout = (cfg.get("bar") or {}).get("layout") if isinstance(cfg, dict) else None
    return layout if isinstance(layout, dict) else {}


def _entries() -> list[dict]:
    out = []
    for section in _layout().values():
        if isinstance(section, list):
            out += [e for e in section if isinstance(e, dict) and isinstance(e.get("id"), str)]
    return out


def find_widget() -> tuple[str | None, dict]:
    """(id, entry) of the user's own Agents widget on the bar, else (None, {}). The stock widget
    ignores these options, so it doesn't count."""
    for e in _entries():
        if e["id"] != STOCK_WIDGET and WIDGET_RE.match(e["id"]):
            return e["id"], e
    return None, {}


def _inactive_reason() -> str:
    if any(e["id"] == STOCK_WIDGET for e in _entries()):
        return ("The bar uses Omarchy's built-in Agents widget, which has no options. "
                "Switch to your own copy of it (omarchy plugin clone omarchy.agents) to use these.")
    return "No Agents widget is on the bar yet."


def state() -> dict:
    wid, entry = find_widget()
    options = []
    for o in OPTIONS:
        raw = entry.get(o["key"])
        options.append({**o, "value": o["default"] if raw is None else raw, "custom": raw is not None})
    shown = entry.get("providers") if isinstance(entry.get("providers"), dict) else {}
    providers = [{"id": pid, "name": name,
                  "enabled": not (isinstance(shown.get(pid), dict) and shown[pid].get("enabled") is False)}
                 for pid, name in PROVIDERS.items()]
    return {"active": wid is not None, "widget": wid, "reason": "" if wid else _inactive_reason(),
            "options": options, "providers": providers, "desktops": len(sessions())}


def _validate(key: str, value):
    """The JSON to write for `key`, or None to clear it. Raises ValueError when it's not allowed."""
    o = BY_KEY.get(key)
    if o is None:
        raise ValueError(f"unknown option: {key}")
    if value is None or (o["kind"] == "color" and value == ""):
        return None
    if o["kind"] == "bool":
        if not isinstance(value, bool):
            raise ValueError(f"{o['label']} must be on or off")
        return value
    if o["kind"] == "color":
        if not isinstance(value, str) or not COLOR_RE.match(value):
            raise ValueError(f"{o['label']} must be a color like #ff9e64")
        return value.lower()
    if isinstance(value, bool) or not isinstance(value, (int, float)) or value != int(value):
        raise ValueError(f"{o['label']} must be a whole number")
    value = int(value)
    if not o["min"] <= value <= o["max"]:
        raise ValueError(f"{o['label']} must be between {o['min']} and {o['max']}{o.get('unit', '')}")
    return value


def _bar_set(widget: str, key: str, value) -> None:
    sess = sessions()
    if not sess:
        raise AgentsPanelError("No logged-in desktop found, so the bar can't be changed right now.")
    uid, rundir = sess[0]
    r = run_as_user(uid, rundir, [OMARCHY, "bar", "set", widget, key, json.dumps(value), "--json"],
                    extra_env=OMARCHY_ENV, timeout=TIMEOUT)
    if r is None:
        raise AgentsPanelError("Couldn't run omarchy in your desktop session.")
    if r.returncode != 0:
        raise AgentsPanelError((r.stderr or r.stdout or "omarchy bar set failed").strip().splitlines()[-1])


def update(body: dict) -> dict:
    """body: {"options": {key: value|None}, "providers": {id: bool}, "reset": true}. Everything is
    checked before anything is written, so a bad value changes nothing."""
    if not isinstance(body, dict):
        raise ValueError("expected a JSON object")
    wid, entry = find_widget()
    if wid is None:
        raise AgentsPanelError(_inactive_reason())
    writes: list[tuple[str, object]] = []
    if body.get("reset") is True:
        writes += [(o["key"], None) for o in OPTIONS if o["group"] != "agents"]
    opts = body.get("options") or {}
    if not isinstance(opts, dict):
        raise ValueError("options must be an object")
    for key, value in opts.items():
        writes.append((key, _validate(key, value)))
    provs = body.get("providers") or {}
    if not isinstance(provs, dict):
        raise ValueError("providers must be an object")
    if provs:
        current = entry.get("providers") if isinstance(entry.get("providers"), dict) else {}
        merged = {k: dict(v) if isinstance(v, dict) else {"enabled": True} for k, v in current.items()}
        for pid, shown in provs.items():
            if pid not in PROVIDERS:
                raise ValueError(f"unknown agent: {pid}")
            if not isinstance(shown, bool):
                raise ValueError(f"{PROVIDERS[pid]} must be on or off")
            merged.setdefault(pid, {})["enabled"] = shown
        writes.append(("providers", merged))
    if not writes:
        return state()
    with _lock:
        for key, value in writes:
            _bar_set(wid, key, value)
    return state()
