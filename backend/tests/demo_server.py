"""Run CoolPilot with example data - for screenshots and working on the UI
without the hardware. Nothing is read from or written to the real machine:
sysfs, config and the black box all live in temporary folders, and the journal,
nvidia-smi and powerprofilesctl are hidden.

    cd backend && uv run python tests/demo_server.py      # http://127.0.0.1:8790
"""
from __future__ import annotations

import json
import math
import os
import random
import sys
import threading
import time
import types

sys.path.insert(0, os.path.dirname(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(__file__), ".."))
import conftest  # noqa: E402  (sets the COOLPILOT_* folders to temp dirs)
from conftest import ARM, build, w  # noqa: E402

PORT = int(os.environ.get("COOLPILOT_DEMO_PORT", "8790"))
os.environ["COOLPILOT_PORT"] = str(PORT)
os.environ["COOLPILOT_DIST"] = os.path.join(os.path.dirname(__file__), "..", "..", "frontend", "dist")

from coolpilot import vibe_app, wipe_files  # noqa: E402
from coolpilot.desktop import display_backends, display_layout, monitors, pointer, workspaces  # noqa: E402
from coolpilot.hw import gpu  # noqa: E402
from coolpilot.monitoring import alerts, blackbox, crash_diagnostics  # noqa: E402
from coolpilot.tuning import config_store, profiles, stability  # noqa: E402

NOW = time.time()
DAY = 86400
GPU = "sys/devices/pci0000:00/0000:00:01.1/0000:01:00.0"
rnd = random.Random(7)


def fake_hardware() -> None:
    build()
    w("sys/class/dmi/id/product_serial", "EXAMPLE0SERIAL")
    w("sys/class/dmi/id/bios_version", "FA507NVR.305")
    w("sys/class/dmi/id/bios_date", "03/14/2026")
    w("sys/class/power_supply/ACAD/online", 1)
    w("sys/class/power_supply/BAT1/capacity", 80)
    w("sys/class/power_supply/BAT1/status", "Not charging")
    w(f"{GPU}/power/runtime_status", "active")
    w(f"{ARM}/nv_dynamic_boost/min_value", 5)
    w("sys/class/power_supply/BAT1/power_now", 0)
    w("proc/cpuinfo", "processor\t: 0\nmodel name\t: AMD Ryzen 7 7435HS\n")
    # the Processes page lists /proc under the fake root, so the demo needs some
    w("proc/meminfo", "MemTotal: 16000000 kB\nMemFree: 3000000 kB\nMemAvailable: 9000000 kB\nBuffers: 200000 kB\nCached: 4000000 kB\n"
      "SReclaimable: 600000 kB\nSwapTotal: 8388608 kB\nSwapFree: 7340032 kB")
    for pid, name, rss, cmd in ((1201, "firefox", 2411520, "/usr/lib/firefox/firefox --new-window"), (1388, "code", 1310720, "/usr/share/code/code"),
                                (1520, "Hyprland", 412672, "Hyprland"), (1744, "slack", 902144, "/usr/lib/slack/slack --enable-features=UseOzonePlatform"),
                                (2210, "ollama", 3145728, "ollama serve")):
        w(f"proc/{pid}/status", f"Name:\t{name}\nVmRSS:\t{rss} kB")
        with open(os.path.join(conftest.ROOT, f"proc/{pid}/cmdline"), "wb") as f:
            f.write(cmd.replace(" ", "\0").encode() + b"\0")
    w("sys/class/power_supply/BAT1/energy_full", 84100000)
    w("sys/class/power_supply/BAT1/energy_full_design", 90000000)
    w("sys/class/hwmon/hwmon2/name", "nvme")
    w("sys/class/hwmon/hwmon2/temp1_input", 41850)
    for i, t in ((3, 47500), (4, 46250)):
        w(f"sys/class/hwmon/hwmon{i}/name", "spd5118")
        w(f"sys/class/hwmon/hwmon{i}/temp1_input", t)


# --------------------------------------------------------------------------- #
# a month of history: hot with crashes until Stability mode went on 12 days ago
# --------------------------------------------------------------------------- #
STAB_FROM = NOW - 12 * DAY
CRASH_DAYS = [29.3, 27.8, 26.1, 25.5, 23.2, 21.9, 20.4, 18.7, 17.2, 16.6, 15.1, 13.4]


def boots() -> list[dict]:
    out = [{"index": 0, "boot_id": "0" * 32, "start": NOW - 5 * 3600, "end": NOW, "ending": "running", "minutes": 300}]
    t = NOW - 5 * 3600 - 600
    i = 1
    crash_ends = sorted((NOW - d * DAY for d in CRASH_DAYS), reverse=True)
    while t > NOW - 31 * DAY:
        start = t - rnd.uniform(4, 11) * 3600
        crash = next((c for c in crash_ends if start < c <= t), None)
        end = crash or t
        out.append({"index": -i, "boot_id": f"{i:032x}", "start": start, "end": end,
                    "ending": "crash" if crash else "clean", "minutes": int((end - start) / 60)})
        t = start - rnd.uniform(0.02, 0.15) * 3600  # a quick restart
        i += 1
    return out


BOOTS = boots()


def temp_at(ts: float) -> tuple[float, float]:
    """(cpu, gpu) °C: daily rhythm, hotter before Stability mode."""
    hour = time.localtime(ts).tm_hour
    busy = 0.5 + 0.5 * math.sin((hour - 9) / 24 * 2 * math.pi)
    if ts < STAB_FROM:
        cpu = 70 + 18 * busy + rnd.uniform(-4, 6)
        gpu_t = 58 + 14 * busy + rnd.uniform(-3, 4)
    else:
        cpu = 54 + 9 * busy + rnd.uniform(-3, 3)
        gpu_t = 46 + 7 * busy + rnd.uniform(-2, 2)
    return round(cpu, 1), round(gpu_t, 1)


def fake_blackbox() -> None:
    con = blackbox.connect()
    sessions = [b for b in BOOTS]
    rows = []
    for b in sessions:
        stab = 1 if b["start"] >= STAB_FROM else 0
        for m in range(int(b["start"] // 60 * 60), int(b["end"]), 60):
            cpu, g = temp_at(m)
            rows.append((m, b["boot_id"], 30, cpu, cpu + rnd.uniform(1, 6), g, g + rnd.uniform(1, 4),
                         rnd.uniform(8, 45) if not stab else rnd.uniform(5, 25), rnd.uniform(18, 34) if not stab else rnd.uniform(9, 16),
                         (3600 if not stab else 2900) + rnd.uniform(-300, 300), 1, stab,
                         "quiet" if stab else "performance"))
    con.executemany("INSERT OR REPLACE INTO minutes VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?)", rows)
    # the last two minutes before each crash, every 2 s
    for b in sessions:
        if b["ending"] != "crash":
            continue
        samples = []
        for k in range(60):
            ts = b["end"] - 120 + k * 2
            cpu, g = temp_at(ts)
            samples.append({"ts": ts, "boot": b["boot_id"], "cpu_temp": cpu + k * 0.1, "cpu_mhz": 4100 + rnd.randint(-300, 300),
                            "cpu_usage": rnd.uniform(40, 90), "load1": 6.5, "gpu_temp": g, "gpu_w": rnd.uniform(40, 90),
                            "gpu_state": "active", "ssd_temp": 48.0, "ram_temp": 55.0, "fan1": 4200, "fan2": 4100,
                            "bat_w": 25.0, "bat_v": 16.4, "bat_pct": 100, "ac": 1,
                            "profile": "performance", "stability": 0})
        con.execute("INSERT OR REPLACE INTO crashes VALUES (?,?,?,?)", (b["boot_id"], b["start"], b["end"], json.dumps(samples)))
    # the last 3 hours of raw readings (what the recorder keeps for 3 days)
    rows = []
    for k in range(5400):
        ts = NOW - 3 * 3600 + k * 2
        cpu, g = temp_at(ts)
        rows.append({"ts": ts, "boot": "0" * 32, "cpu_temp": cpu, "cpu_mhz": 2700, "cpu_usage": 12.0,
                     "load1": 0.8, "gpu_temp": g, "gpu_w": 11.0, "gpu_state": "active", "ssd_temp": 42.0,
                     "ram_temp": 47.0, "fan1": 2900, "fan2": 2750, "bat_w": 0.0, "bat_v": 16.9,
                     "bat_pct": 80, "ac": 1, "profile": "quiet", "stability": 1})
    con.executemany(f"INSERT INTO samples VALUES ({', '.join('?' * len(blackbox.COLS))})",
                    [[r[c] for c in blackbox.COLS] for r in rows])
    con.commit()
    con.close()


FAKE_INPUT_LUA = """-- Personal input configuration for Omarchy (example)
hl.config({
  input = {
    kb_layout = "us",
    repeat_rate = 40,
    repeat_delay = 250,

    -- BEGIN COOLPILOT POINTER (managed by CoolPilot - edits only this block) --
    sensitivity = 0.0,
    accel_profile = "flat",
    -- END COOLPILOT POINTER --

    touchpad = {
      natural_scroll = true,
      scroll_factor = 0.4,
    },
  },
})
"""


def fake_pointer() -> None:
    """Pointer speed and input.lua come from the logged-in desktop session, not
    sysfs (see desktop/pointer.py) - fake them too, so the demo never reads this
    machine's real Hyprland session or its real input.lua."""
    state = {"touchpad": -0.35, "mouse": 0.15}

    def describe():
        return {"desktop": "hyprland",
                "touchpad": {"available": True, "value": state["touchpad"], "min": pointer.MIN, "max": pointer.MAX},
                "mouse": {"available": True, "value": state["mouse"], "min": pointer.MIN, "max": pointer.MAX}}

    def set_(kind, value):
        state[kind] = value
        return describe()

    pointer.describe = describe
    pointer.set = set_
    pointer.hypr_input_lua = lambda: {"available": True, "content": FAKE_INPUT_LUA, "path": "~/.config/hypr/input.lua"}
    pointer.set_hypr_input_lua = lambda content: {
        "available": True, "content": content, "path": "~/.config/hypr/input.lua", "backup": "input.lua.bak.example"}


def fake_monitors() -> None:
    """Two made-up displays instead of the logged-in desktop's; everything above that is the real code."""
    state = {
        "eDP-1": {"name": "eDP-1", "description": "Built-in display", "make": "AU Optronics", "model": "B156HAN15.H",
                  "width": 1920, "height": 1080, "refresh_rate": 144.0, "x": 0, "y": 0, "scale": 1.25, "transform": 0,
                  "focused": True, "disabled": False, "mirror_of": None,
                  "available_modes": ["1920x1080@144.00Hz", "1920x1080@60.00Hz"]},
        "HDMI-A-1": {"name": "HDMI-A-1", "description": "Dell Inc. DELL U2723QE", "make": "Dell Inc.", "model": "DELL U2723QE",
                     "width": 2560, "height": 1440, "refresh_rate": 60.0, "x": 1536, "y": -200, "scale": 1.0, "transform": 0,
                     "focused": False, "disabled": False, "mirror_of": None,
                     "available_modes": ["2560x1440@60.00Hz", "1920x1080@60.00Hz", "1920x1080@50.00Hz", "1280x720@60.00Hz"]},
    }

    def apply(_session, layout):
        for m in layout:
            w, h, rate = display_layout.parse_mode(m["mode"])
            state[m["name"]].update(disabled=not m["enabled"], mirror_of=m["mirror_of"], x=m["x"], y=m["y"], width=w, height=h,
                                    refresh_rate=rate, scale=m["scale"], transform=m["transform"])

    backend = types.SimpleNamespace(TRAITS=display_backends.Traits("Demo"), apply=apply,
                                    read=lambda _session: [dict(m) for m in state.values()])
    display_backends.find = lambda: (backend, None)
    monitors.identify = lambda: {"shown": 2}


def fake_workspaces() -> None:
    """Workspace/window state comes from the logged-in Hyprland session - fake
    it too, same reason as fake_pointer()."""
    windows = {
        1: [{"address": "0xaaa1", "title": "CoolPilot", "class": "brave-browser", "floating": False},
            {"address": "0xaaa2", "title": "~/coolpilot", "class": "foot", "floating": False}],
        2: [{"address": "0xaaa3", "title": "Spotify", "class": "spotify", "floating": False}],
    }
    active = {"id": 1}

    def describe():
        return {"available": True, "workspaces": [
            {"id": n, "monitor": "eDP-1" if n % 2 else "HDMI-A-1", "active": n == active["id"],
             "windows": windows.get(n, [])}
            for n in range(1, 11)]}

    def switch(workspace):
        active["id"] = workspace
        return describe()

    def move(address, workspace, follow=False):
        found = None
        for ws in list(windows):
            keep = []
            for w in windows[ws]:
                if w["address"] == address:
                    found = w
                else:
                    keep.append(w)
            windows[ws] = keep
        windows.setdefault(workspace, []).append(found or {"address": address, "title": "window", "class": "", "floating": False})
        if follow:
            active["id"] = workspace
        return describe()

    workspaces.describe = describe
    workspaces.switch = switch
    workspaces.move = move


def fake_settings() -> None:
    profiles.save_current("Uni lectures", "Silent and cool for long days on battery")
    stability.turn_on()
    profiles.set_boot("Stability")
    config_store.update_config(keyboard_rgb={"mode": "breathing", "rgb": [255, 140, 0], "speed": 1})
    config_store.update_config(warranty={"start": "2025-06-01", "end": "2027-06-01", "territory": "International", "note": None},
                           crash_seen=BOOTS[1]["boot_id"],
                           report_symptoms="Freezes or restarts when the laptop is lifted or moved while busy. "
                                           "No error message; the screen stops and it reboots after a few seconds.")
    now = time.time()
    config_store.update_config(alerts_recent=[
        {"id": "a2", "kind": "cpu_hot", "ts": now - 3 * DAY, "title": "CPU is very hot: 92°C",
         "body": "Put the laptop on a hard, flat surface and let it cool down.", "critical": True, "sent": now},
        {"id": "a3", "kind": "crash", "ts": STAB_FROM - DAY * 1.4, "title": "The laptop froze or restarted",
         "body": "It stopped unexpectedly. Open CoolPilot → History to see what the black box recorded.", "critical": True, "sent": now},
    ])


class FakeWipe:
    """A stand-in for the wipe helper: made-up files, a made-up wipe that takes a few
    seconds. Nothing on this machine is listed, read or touched."""

    EXAMPLE = [
        ("/home/demo/Documents/passport-scan.pdf", "file", "wiped", "Overwritten in place on a hard disk, then deleted.", 2_400_000, 1, 0, "hdd", "ext4"),
        ("/home/demo/Pictures/holiday", "folder", "cleaned", "Overwritten, but an SSD's hidden spare area can't be reached.", 188_000_000, 64, 2, "ssd", "ext4"),
        ("/run/media/demo/USB/old-notes.txt", "file", "cleaned", "Overwritten, but flash memory has a hidden spare area that can't be reached.", 14_000, 1, 0, "flash", "exfat"),
        ("/home/demo/.snapshots/backup.tar", "file", "deleted", "This filesystem never overwrites in place, so the old contents stay until the space is reused.", 51_000_000, 1, 0, "ssd", "btrfs"),
        ("/etc", "folder", "blocked", "This belongs to the system.", 0, 0, 0, "ssd", "ext4"),
    ]

    def __init__(self) -> None:
        self.reset()
        # COOLPILOT_DEMO_WIPE=review|wiping|done|space starts the page part-way, for screenshots
        start = os.environ.get("COOLPILOT_DEMO_WIPE", "")
        if start:
            self.add([e[0] for e in self.EXAMPLE])
        if start in ("wiping", "done"):
            self.wipe(False)
            if start == "done":
                self.t0 -= 60
        elif start == "space":
            self.start_space("/")

    def reset(self):
        self.items, self.state, self.job, self.t0, self.id, self.space = [], "review", "files", 0.0, 0, None

    def _tick(self):
        if self.state == "wiping" and time.time() - self.t0 > 6:
            self.state = "done"
            if self.job == "space":
                self.space = {"drive": "/", "system": True, "end": "reserve", "written": 412_000_000_000, "freeAfter": 5_400_000_000,
                              "keptBySystem": 0, "unwritable": 90_000_000, "error": "", "cleaned": True, "leftover": "",
                              "awake": True, "reserve": 5_368_709_120}

    def status(self):
        self._tick()
        wiping = self.state == "wiping"
        f = min(1.0, (time.time() - self.t0) / 6) if wiping else 1.0
        total = 3_000_000_000 if self.job == "space" else sum(i.get("bytes", 0) for i in self.items) or 1
        prog = {"path": "/home/demo/Pictures/holiday/IMG_0412.jpg", "bytesDone": int(total * f), "bytesTotal": total, "filesDone": int(64 * f),
                "filesTotal": 64, "speed": 210e6, "elapsed": time.time() - self.t0} if self.state != "review" else {}
        results = [{"id": i["id"], "level": i["verdict"], "removed": i.get("files", 0), "expected": i.get("files", 0), "complete": not i["blocked"],
                    "stopped": False, "problems": [], "problemCount": 0, "partly": 0, "emptied": 0,
                    "record": "removed" if any(i["path"] == t[0] for t in self.TRASH) else "none"} for i in self.items] if self.state == "done" and self.job == "files" else []
        return {"available": True, "user": "demo", "state": self.state, "job": self.job, "items": self.items, "scanning": 0,
                "ready": self.state == "review" and any(not i["blocked"] for i in self.items), "notice": None, "progress": prog,
                "stopping": False, "results": results, "space": self.space, "error": None, "find": getattr(self, "find", None)}

    def add(self, paths):
        for p in paths:
            hit = next((e for e in self.EXAMPLE if e[0] == p), None) or (p, "file", "wiped", "Overwritten in place on a hard disk, then deleted.", 1_000_000, 1, 0, "hdd", "ext4")
            path, typ, verdict, detail, size, files, hidden, media, fs = hit
            self.id += 1
            self.items.append({"id": self.id, "path": path, "scanning": False, "verdict": verdict, "label": verdict.capitalize(), "reason": "", "detail": detail,
                               "blocked": verdict == "blocked", "type": typ, "bytes": size, "files": files, "folders": 0, "hidden": hidden,
                               "hiddenPaths": [".thumbnails", ".nomedia"][:hidden], "links": 0, "readOnly": 0, "otherNames": 0, "otherNamesKeepContents": False,
                               "openIn": [], "keptCount": 0, "kept": [],
                               "drive": {"mountPoint": "/", "filesystem": fs, "media": media, "usb": False, "encrypted": False, "trim": True}})
        return {"ok": True}

    def remove(self, id_):
        self.items = [i for i in self.items if i["id"] != id_]
        return {"ok": True}

    def clear(self):
        self.reset()
        return {"ok": True}

    def wipe(self, clear_read_only):
        self.state, self.job, self.t0 = "wiping", "files", time.time()
        return {"ok": True}

    def stop(self):
        self.state = "done"
        return {"ok": True}

    def browse(self, path):
        base = path or "/home/demo"
        return {"path": base, "parent": "/home" if base != "/" else "", "home": "/home/demo", "truncated": False,
                "entries": [{"name": "Documents", "type": "folder", "size": 0, "hidden": False}, {"name": "Pictures", "type": "folder", "size": 0, "hidden": False},
                            {"name": "passport-scan.pdf", "type": "file", "size": 2_400_000, "hidden": False}, {"name": "notes.txt", "type": "file", "size": 4_200, "hidden": False}]}

    def drives(self):
        return {"drives": [
            {"folder": "/run/media/demo/Archive", "mountPoint": "/run/media/demo/Archive", "filesystem": "ext4", "media": "hdd", "usb": True, "encrypted": False,
             "trim": False, "total": 931_000_000_000, "free": 612_000_000_000, "system": False, "reserve": 0},
            {"folder": "/home/demo", "mountPoint": "/", "filesystem": "btrfs", "media": "ssd", "usb": False, "encrypted": True, "trim": True,
             "total": 953_000_000_000, "free": 418_000_000_000, "system": True, "reserve": 5_368_709_120}]}

    def start_space(self, folder):
        self.reset()
        self.state, self.job, self.t0 = "wiping", "space", time.time()
        return {"ok": True}

    TRASH = [
        ("/home/demo/.local/share/Trash/files/tax-return-2025.pdf", "tax-return-2025.pdf", "/home/demo/Documents/tax-return-2025.pdf", "2026-12-20T09:14:02", "home", "freedesktop", "file", 812_000),
        ("/home/demo/.local/share/Trash/files/old-project", "old-project", "/home/demo/Projects/old-project", "2026-12-18T17:40:11", "home", "freedesktop", "folder", 0),
        ("/run/media/demo/USB/.Trash-1000/files/photo.jpg", "photo.jpg", "/run/media/demo/USB/DCIM/photo.jpg", "2026-12-02T08:00:00", "/run/media/demo/USB", "freedesktop", "file", 3_100_000),
        ("/run/media/demo/Archive/$RECYCLE.BIN/S-1-5-21-1/$RK3J1.docx", "$RK3J1.docx", "C:/Users/Demo/Documents/cv.docx", "2026-11-11T12:30:00", "/run/media/demo/Archive ($RECYCLE.BIN S-1-5-21-1)", "windows", "file", 44_000),
    ]

    def find_deleted(self, path):
        self.find = {"state": "done", "path": path, "total": 4, "truncated": False, "error": "", "recoverable": 2, "partly": 0, "wiped": 1, "unreadable": 0, "unknown": 1,
                     "files": [{"name": "/Documents/tax-2025.pdf", "size": 812_000, "state": "recoverable"}, {"name": "/Photos/IMG_0412.jpg", "size": 3_100_000, "state": "recoverable"},
                               {"name": "/Documents/passport-scan.pdf", "size": 2_400_000, "state": "wiped"}, {"name": "/notes.txt", "size": 9, "state": "unknown"}]}
        return {"ok": True}

    def trash(self):
        return {"items": [{"path": p, "name": n, "origin": o, "deleted": d, "where": w, "kind": k, "type": t, "bytes": b}
                          for p, n, o, d, w, k, t, b in self.TRASH], "truncated": False}

    def leftovers(self):
        return {"items": []}

    def remove_leftovers(self):
        return {"items": []}


class FakeVibe:
    """The Set up Vibe page: nothing is installed, opened or removed. A setup only plays its log."""
    LOG = ["Checking this computer: Arch Linux, Hyprland, pacman", "[1/5] Folder        ~/Vibe created",
           "[2/5] Folder icon   set for Folio", "[3/5] GitHub CLI    installing github-cli",
           "[4/5] Vibe app      version 0.1.0 from github.com/ahmad-el-abdallah/vibe/releases",
           "[5/5] Check         vibe 0.1.0 opens and works", "", "Done. Open Vibe from your app menu, or type: vibe"]

    def __init__(self) -> None:
        self.installed, self.started, self.folder = False, 0.0, vibe_app.DEFAULT_FOLDER

    def status(self):
        step = min(int(time.time() - self.started), len(self.LOG)) if self.started else 0
        done = step == len(self.LOG)
        self.installed = self.installed or done
        on = self.installed
        return {"folder": self.folder, "folder_exists": on, "folder_icon": on, "file_managers": ["Folio"], "git": True,
                "gh": on, "account": "example" if on else None, "source": on,
                "app": {"command": "vibe", "version": "0.1.0", "bytes": 2_600_000} if on else None,
                "setup": "running" if self.started and not done else "ok" if on else "idle", "log_tail": self.LOG[:step]}

    def start_setup(self, folder, folder_icon, source):
        vibe_app.check_folder(folder)
        self.folder, self.started = folder.strip(), time.time()
        return self.status()

    def remove(self):
        self.installed, self.started = False, 0.0
        return self.status()


def live() -> None:
    """Keep the sensor readings moving so the dashboard is alive (fast enough for
    headless screenshots, where the page's clock runs faster than real time)."""
    t = 0
    while True:
        t += 1
        cpu = 57 + 3 * math.sin(t / 40) + rnd.uniform(-1, 1)
        w("sys/class/hwmon/hwmon5/temp1_input", int(cpu * 1000))
        w("sys/class/hwmon/hwmon7/fan1_input", 2900 + rnd.randint(-40, 40))
        w("sys/class/hwmon/hwmon7/fan2_input", 2750 + rnd.randint(-40, 40))
        for c in range(2):
            w(f"sys/devices/system/cpu/cpu{c}/cpufreq/scaling_cur_freq", rnd.randint(2400000, 3000000))
        busy = 20 * t + rnd.randint(0, 8)
        w("proc/stat", f"cpu  {busy} 0 {busy // 3} {160 * t} 0 0 0 0 0 0")
        time.sleep(0.2)


def main() -> None:
    fake_hardware()
    crash_diagnostics.crash_history = lambda limit=30: BOOTS[:limit]
    gpu.snapshot = lambda: {"present": True, "state": "active", "name": "NVIDIA GeForce RTX 4060 Laptop GPU",
                            "temp": 47.0, "watts": 11.8, "mhz": 210.0, "mem_mhz": 405.0, "usage": 3.0,
                            "vram_used": 412.0, "vram_total": 8188.0, "pstate": "P8", "driver": "580.95"}
    alerts.sessions = lambda: [(1000, "/nonexistent")]   # looks logged in; nothing can be shown
    wipe_files.service = FakeWipe()
    vibe = FakeVibe()
    vibe_app.status, vibe_app.start_setup, vibe_app.remove = vibe.status, vibe.start_setup, vibe.remove
    vibe_app.open_app = lambda: {"ok": True}
    fake_pointer()
    fake_monitors()
    fake_workspaces()
    fake_blackbox()
    fake_settings()
    blackbox._last = {"ts": time.time(), "gpu_temp": 47.0, "gpu_state": "active"}
    blackbox._thread = threading.Thread(target=threading.Event().wait, daemon=True)  # "recorder running"
    blackbox._thread.start()
    threading.Thread(target=live, daemon=True).start()
    from waitress import serve

    from coolpilot.app import create_app
    print(f"CoolPilot demo: http://127.0.0.1:{PORT}  (example data in {conftest.ROOT})")
    serve(create_app("demo-token"), host="127.0.0.1", port=PORT, threads=8)


if __name__ == "__main__":
    main()
