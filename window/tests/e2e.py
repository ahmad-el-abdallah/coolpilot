#!/usr/bin/env python3
"""The window against the real C++ service (coolpilotd) on the contract tests' fake machine, offscreen.

    python3 window/tests/e2e.py path/to/coolpilot-window path/to/coolpilotd

smoke.py answers the window from fixtures copied from the Python service; this is the one check against the service
the window will really talk to. Every page must draw and print no QML warning, and the service must not print a
sanitizer report. Exit 0 when all is well."""
import os
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "..", "backend", "contract"))
import faketree  # noqa: E402  (builds the fake machine in temporary folders)
import smoke  # noqa: E402

PAGES = ["dashboard", "power", "battery", "gpu", "fans", "stability", "displays", "workspaces", "nightlight", "input", "alerts", "system",
         "profiles", "history", "report", "diagnostics", "processes", "docker", "wipe", "vibe", "omega-agent"]


def main(window, service):
    faketree.reset()
    sock = os.path.join(faketree.RUN_USER, "e2e.sock")
    env = {"PATH": faketree.BIN, "HOME": faketree.CONF, "COOLPILOT_SOCKET": sock, "COOLPILOT_SYSFS_ROOT": faketree.ROOT,
           "COOLPILOT_CONFIG_DIR": faketree.CONF, "COOLPILOT_DATA_DIR": faketree.DATA, "COOLPILOT_DIAG_DIR": faketree.DIAG,
           "COOLPILOT_RUN_USER": faketree.RUN_USER, "COOLPILOT_SESSION_HOME": faketree.SESSION_HOME,
           "DOCKER_HOST": "unix://" + os.path.join(faketree.RUN_USER, "no-docker.sock"), "COOLPILOT_BLACKBOX_INTERVAL": "3600",
           "COOLPILOT_DISPLAY_WATCH_INTERVAL": "3600"}
    log = tempfile.NamedTemporaryFile("w+", prefix="coolpilot-e2e-service-", suffix=".log", delete=False)
    proc = subprocess.Popen([service], env=env, stdout=log, stderr=subprocess.STDOUT)
    failed = 0
    try:
        for _ in range(100):
            if os.path.exists(sock) or proc.poll() is not None:
                break
            time.sleep(0.1)
        for page in PAGES:
            r, shot = smoke.run(window, sock, "--page", page)
            ok = r.returncode == 0 and os.path.exists(shot) and os.path.getsize(shot) > 10000 and not smoke.warnings(r.stderr)
            failed += smoke.check(f"{page} draws against the service", ok, (r.stderr[-400:] or f"exit {r.returncode}"))
    finally:
        proc.terminate()
        proc.wait(10)
        log.flush()
        log.seek(0)
        text = log.read()
    bad = [l for l in text.splitlines() if "Sanitizer" in l or "runtime error" in l]
    failed += smoke.check("the service printed no sanitizer report", not bad, "; ".join(bad[:3]))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1], sys.argv[2]))
