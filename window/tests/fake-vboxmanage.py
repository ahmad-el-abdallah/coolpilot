#!/usr/bin/env python3
"""A stand-in for VBoxManage, for the contract tests, smoke.py and screenshots.py. It keeps its machines in $FAKE_VBOX/machines.json, writes every
call to $FAKE_VBOX/calls (one JSON list a line), and prints what VirtualBox 7.2 prints. $FAKE_VBOX/fail holds words: a call with them all fails."""
import json
import os
import sys
import uuid

HOME = os.environ["FAKE_VBOX"]
STORE = os.path.join(HOME, "machines.json")
args = sys.argv[1:]
with open(os.path.join(HOME, "calls"), "a") as f:
    f.write(json.dumps(args) + "\n")


def die(words):
    print("VBoxManage: error: " + words + "\nVBoxManage: error: Details: code VBOX_E_OBJECT_NOT_FOUND", file=sys.stderr)
    sys.exit(1)


try:
    with open(os.path.join(HOME, "fail")) as f:
        words = f.read().split()
    if words and all(w in args for w in words):
        die("It went wrong")
except OSError:
    pass
try:
    with open(STORE) as f:
        db = json.load(f)
except OSError:
    db = {"frontend": "default", "machines": {}}


def save():
    with open(STORE + ".part", "w") as f:
        json.dump(db, f)
    os.replace(STORE + ".part", STORE)


def find(name):
    for i, m in db["machines"].items():
        if name in (i, m["name"]):
            return i, m
    die(f"Could not find a registered machine named '{name}'")


NAMES = {"--memory": "memory", "--cpus": "cpus", "--vram": "vram", "--graphicscontroller": "graphicscontroller", "--accelerate-3d": "accelerate3d", "--audio-driver": "audio",
         "--nic1": "nic1", "--bridge-adapter1": "bridgeadapter1", "--clipboard-mode": "clipboard", "--drag-and-drop": "draganddrop", "--default-frontend": "defaultfrontend",
         "--name": "name"}
verb, rest = args[0], args[1:]
if verb == "--version":
    print("7.2.22r175245")
elif verb == "list" and rest[0] == "vms":
    for i, m in db["machines"].items():
        print(f'"{m["name"]}" {{{i}}}')
elif verb == "list" and rest[0] == "systemproperties":
    print(f"API version:                     7_2\nDefault machine folder:          {HOME}\nDefault frontend:                {db['frontend']}")
elif verb == "list" and rest[0] == "bridgedifs":
    print("Name:            eno1\nIPAddress:       0.0.0.0\nStatus:          Up\n\nName:            wlan0\nIPAddress:       192.0.2.7\nStatus:          Up\n")
elif verb == "setproperty":
    db["frontend"] = rest[1]
    save()
elif verb == "showvminfo":
    i, m = find(rest[0])
    for k, v in {"UUID": i, "CfgFile": f"{HOME}/{m['name']}/{m['name']}.vbox", **m}.items():
        if k not in ("slots", "zoom"):
            print(f'{k}={v}' if isinstance(v, int) else f'{k}="{v}"')
    for k, v in m.get("slots", {}).items():
        print(f'"{k}"="{v}"')
elif verb == "createvm":
    i, name = str(uuid.uuid4()), rest[rest.index("--name") + 1]
    os.makedirs(f"{HOME}/{name}", exist_ok=True)
    db["machines"][i] = {"name": name, "ostype": rest[rest.index("--ostype") + 1], "VMState": "poweroff", "memory": 128, "cpus": 1, "vram": 8, "slots": {}}
    save()
    print(f"Virtual machine '{name}' is created and registered.\nUUID: {i}\nSettings file: '{HOME}/{name}/{name}.vbox'")
elif verb == "modifyvm":
    i, m = find(rest[0])
    if m["VMState"] not in ("poweroff", "aborted"):
        die("The machine is not mutable")
    for option, value in zip(rest[1::2], rest[2::2]):
        if option in NAMES:
            m[NAMES[option]] = int(value) if value.isdigit() else value
    save()
elif verb == "storageattach":
    i, m = find(rest[0])
    o = dict(zip(rest[1::2], rest[2::2]))
    at = f"{o['--port']}-{o['--device']}"
    m["slots"][f"{o['--storagectl']}-{at}"] = o["--medium"]
    if o["--type"] == "dvddrive":
        m["slots"][f"{o['--storagectl']}-IsEjected-{at}"] = "off"
    else:
        m["slots"][f"{o['--storagectl']}-ImageUUID-{at}"] = str(uuid.uuid4())
    save()
elif verb == "showmediuminfo":
    print("Capacity:       40960 MBytes")
elif verb == "unregistervm":
    i, m = find(rest[0])
    del db["machines"][i]
    save()
elif verb == "startvm":
    i, m = find(rest[0])
    m["VMState"] = "running"
    m["SessionName"] = {"gui": "GUI/Qt"}.get(rest[rest.index("--type") + 1], "headless")
    save()
elif verb == "controlvm":
    i, m = find(rest[0])
    new = {"poweroff": "poweroff", "shutdown": "poweroff", "acpipowerbutton": "poweroff", "pause": "paused", "resume": "running", "savestate": "saved"}.get(rest[1])
    if new:
        m["VMState"] = new
    if rest[1] == "setvideomodehint":
        m["VideoMode"] = f"{rest[2]},{rest[3]},{rest[4]}"
    if rest[1] in ("clipboard", "draganddrop"):
        m[rest[1]] = rest[-1]
    save()
elif verb == "discardstate":
    i, m = find(rest[0])
    m["VMState"] = "poweroff"
    save()
elif verb == "snapshot":
    i, m = find(rest[0])
    if rest[1] == "take":
        m.update(SnapshotName=rest[2], SnapshotUUID=str(uuid.uuid4()))
        m["CurrentSnapshotUUID"] = m["SnapshotUUID"]
    elif rest[1] == "delete":
        for k in ("SnapshotName", "SnapshotUUID", "CurrentSnapshotUUID"):
            m.pop(k)
    save()
elif verb == "getextradata":
    i, m = find(rest[0])
    print("WARNING: The character device /dev/vboxdrv does not exist.\nAnd more: words")   # Debian's and Ubuntu's own warning comes before any answer
    print(f"Value: {m['zoom']}" if m.get("zoom") else "No value set!")
elif verb == "setextradata":
    i, m = find(rest[0])
    m["zoom"] = rest[2] if len(rest) > 2 else None
    save()
elif verb == "unattended" and rest[0] == "detect":
    if "win" in rest[1].lower():
        print('OSTypeId="Windows10_64"\nOSVersion="10.0.19041"\nImageIndex1="Windows 10 Home (10.0 / x64 / en-US)"\nImageIndex2="Windows 10 Pro N (10.0 / x64 / en-US)"\n'
              'ImageIndex3="Windows 10 Pro (10.0 / x64 / en-US)"\nIsInstallSupported="on"')
    else:
        print('OSTypeId="Debian_64"\nIsInstallSupported="on"')
elif verb == "unattended":
    i, m = find(rest[1])
    if os.path.exists(os.path.join(HOME, "old")) and any(a.startswith("--user-password-file") for a in rest):   # VirtualBox 7.0
        print("VBoxManage: error: Unknown option: --user-password-file=x", file=sys.stderr)
        sys.exit(2)
    kept = {}
    for a in rest[2:]:   # what the files held while they were there
        k, _, v = a.partition("=")
        if k in ("--user-password-file", "--password-file", "--post-install-template"):
            with open(v) as f:
                kept[k] = {"text": f.read(), "mode": os.stat(v).st_mode & 0o777}
    with open(os.path.join(HOME, "unattended.json"), "w") as f:
        json.dump(kept, f)
    with open(f"{HOME}/{m['name']}/Unattended-{i}-aux-iso.viso", "w") as f:
        f.write("secret")
    m["slots"].update({"SATA Controller-1-0": "/win.iso", "SATA Controller-2-0": f"/Unattended-{i}-aux-iso.viso", "SATA Controller-IsEjected-2-0": "off"})
    save()
