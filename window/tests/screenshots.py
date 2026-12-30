#!/usr/bin/env python3
"""Makes the pictures of docs/screenshots/: every page of the window, offscreen, on the example answers of smoke.py (no hardware,
nothing read from this machine; the colours follow the Omarchy theme of whoever runs it).

    python3 window/tests/screenshots.py path/to/coolpilot-window [out-folder]

The Wipe & recover page is shown with the stand-in helpers of smoke.py, Docker with the example containers, and Virtual machines with a stand-in VirtualBox."""
import os
import shutil
import socketserver
import sys
import tempfile
import threading

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import smoke  # noqa: E402

PAGES = ["dashboard", "stability", "power", "fans", "gpu", "battery", "input", "displays", "workspaces", "nightlight", "processes", "alerts",
         "profiles", "system", "docker", "vibe", "omega-agent", "wipe", "recover", "vms"]


def main(binary, out):
    os.makedirs(out, exist_ok=True)
    folder = tempfile.mkdtemp(prefix="coolpilot-shots-")
    sock = os.path.join(folder, "socket")
    server = socketserver.ThreadingUnixStreamServer(sock, smoke.SocketHandler)
    server.daemon_threads = True
    threading.Thread(target=server.serve_forever, daemon=True).start()
    failed = 0
    for page in PAGES:
        more = {"OMARCHY_LOOK_SIZE": "1280x860", "OMARCHY_LOOK_DELAY_MS": "4000"}
        start = ["--page", page]
        if page == "wipe":
            more.update(COOLPILOT_WIPE_HELPER=smoke.stand_in("fake-wipe-helper.py", "find"), OMARCHY_LOOK_DELAY_MS="8000")
        elif page == "recover":   # the other side of the wipe page, which only the search opens from outside
            start = []
            more.update(COOLPILOT_RECOVER_HELPER=smoke.stand_in("fake-recover-helper.py", "found"), OMARCHY_LOOK_TYPE="/recover deleted files\n", OMARCHY_LOOK_DELAY_MS="9000")
        elif page == "vms":
            more.update(smoke.virtualbox())
        r, shot = smoke.run(binary, sock, *start, env_more=more)
        if r.returncode == 0 and os.path.exists(shot) and os.path.getsize(shot) > 10000:
            shutil.copy(shot, os.path.join(out, page + ".png"))
            print("ok   ", page)
        else:
            failed += 1
            print("FAIL ", page, r.stderr[-200:])
    server.shutdown()
    return 1 if failed else 0


if __name__ == "__main__":
    here = os.path.dirname(os.path.abspath(__file__))
    sys.exit(main(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else os.path.join(here, "..", "..", "docs", "screenshots")))
