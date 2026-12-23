"""Services that manage the same settings as CoolPilot and would silently undo its changes."""
from __future__ import annotations

import shutil
import subprocess

CONFLICTS = {
    "asusd": "asusctl daemon - manages performance mode, fan curves and charge limit",
    "tlp": "TLP - manages CPU boost, energy preference and charge thresholds",
    "auto-cpufreq": "auto-cpufreq - manages CPU boost and frequency",
    "tuned": "TuneD - manages CPU and power profiles",
    "laptop-mode": "laptop-mode-tools - manages CPU and power settings",
}


def running_conflicts() -> list[dict]:
    if not shutil.which("systemctl"):
        return []
    try:
        r = subprocess.run(["systemctl", "is-active", *CONFLICTS], capture_output=True, text=True, timeout=5)
    except (OSError, subprocess.TimeoutExpired):
        return []
    states = r.stdout.split()
    return [{"unit": u, "what": CONFLICTS[u]} for u, st in zip(CONFLICTS, states) if st == "active"]
