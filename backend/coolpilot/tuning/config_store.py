"""CoolPilot's saved JSON files, in $COOLPILOT_CONFIG_DIR (default /etc/coolpilot).

config.json holds the current choices; profiles.json and stability.json belong
to the modules of the same name. Every write replaces the file in one step.
"""
from __future__ import annotations

import json
import os

CONFIG_DIR = os.environ.get("COOLPILOT_CONFIG_DIR", "/etc/coolpilot")


def path(name: str) -> str:
    return os.path.join(CONFIG_DIR, name)


def load(name: str, fallback):
    try:
        with open(path(name)) as f:
            return json.load(f)
    except (OSError, ValueError):
        return fallback


def save(name: str, data) -> None:
    os.makedirs(CONFIG_DIR, exist_ok=True)
    tmp = path(name + ".tmp")
    with open(tmp, "w") as f:
        json.dump(data, f, indent=2)
    os.replace(tmp, path(name))


def config() -> dict:
    return load("config.json", {})


def update_config(**kw) -> dict:
    c = config()
    c.update(kw)
    save("config.json", c)
    return c
