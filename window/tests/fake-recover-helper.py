#!/usr/bin/env python3
"""A stand-in for coolpilot-recover, for smoke.py and screenshots.py: `worker` speaks the helper's JSON lines, with the drives, files and state
that FAKE_MODE asks for ("drives", "found" or "deep"). It never touches a drive."""
import json
import os
import sys

DRIVES = [
    {"id": "sdb", "name": "WDC WD10EZEX", "size": 1000204886016, "media": "hdd", "usb": True, "trim": False, "system": False, "mounted": True, "chance": "good",
     "parts": [{"device": "sdb1", "kind": "ntfs", "label": "Family", "size": 1000202043392, "mountPoint": "/run/media/me/Family"}]},
    {"id": "sdc", "name": "Kingston DataTraveler", "size": 31037849600, "media": "flash", "usb": True, "trim": False, "system": False, "mounted": False, "chance": "good",
     "parts": [{"device": "sdc1", "kind": "exfat", "label": "", "size": 31036801024, "mountPoint": ""}]},
    {"id": "nvme0n1", "name": "Samsung SSD 990", "size": 1024209543168, "media": "ssd", "usb": False, "trim": True, "system": True, "mounted": True, "chance": "none",
     "parts": [{"device": "nvme0n1p2", "kind": "btrfs", "label": "", "size": 1022042832896, "mountPoint": "/"}]}]
FILES = [
    ("IMG_2041.jpg", "Pictures/2019 Beach", 4_812_331, "good", "photo", 1561901000, True), ("IMG_2042.jpg", "Pictures/2019 Beach", 5_120_774, "good", "photo", 1561901060, True),
    ("Birthday.mp4", "Videos", 812_400_120, "damaged", "video", 1583000000, True), ("Thesis final.docx", "Documents/University", 2_310_442, "good", "document", 1552900000, True),
    ("budget.csv", "Documents", 18_230, "unknown", "document", 1549900000, True), ("photo-0184320.jpg", "", 3_204_118, "good", "photo", 0, False)]
mode = os.environ.get("FAKE_MODE", "")
ITEMS = [dict(zip(("id", "name", "folder", "size", "state", "kind", "time", "named"), (i + 1, *f))) for i, f in enumerate(FILES)] if mode in ("found", "deep") else []


def say(**event):
    print(json.dumps(event), flush=True)


if sys.argv[1:] != ["worker"]:
    sys.exit(2)
status = {"state": "idle", "drive": {}, "copy": "", "volumes": [], "notes": [], "counts": {"total": 0, "full": False, "kinds": {}, "states": {}}, "scanned": "", "badReads": 0,
          "stopping": False, "error": "", "restored": {}, "tools": {"photorec": True, "ddrescue": True}}
if ITEMS:
    status.update(state="open", drive=DRIVES[0], scanned="quick", counts={"total": 6, "full": False, "kinds": {"photo": 3}, "states": {"good": 4, "unknown": 1, "damaged": 1}},
                  restored={"folder": "/home/me/Recovered WDC-WD10EZEX 2026-12-28 14-05-11", "verified": 2, "restored": 1, "damaged": 1, "failed": 0, "bytes": 9, "stopped": False,
                            "problems": [{"name": "Videos/Birthday.mp4", "why": "Another file used part of its space."}]})
if mode == "deep":
    status.update(state="deep", restored={}, progress={"fraction": 0.31, "seconds": 2710}, badReads=2, notes=["Part of the drive's own records is damaged, so some names may be missing."])
say(event="status", **status)
for line in sys.stdin:
    command = json.loads(line)
    answers = {"drives": {"drives": DRIVES}, "places": {"places": [{"folder": "/home/me", "name": "Home folder", "free": 610000000000}]},
               "results": {"total": len(ITEMS), "bytes": sum(i["size"] for i in ITEMS), "items": ITEMS}}
    say(event="reply", ok=True, req=command["req"], **answers.get(command["cmd"], {}))
