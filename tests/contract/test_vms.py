"""The Virtual machines page: VirtualBox's machines, their settings and screens, and the making of new ones.

The window answers itself (window/src/tools/vms.cpp, vmcreate.cpp, vbox.cpp). VirtualBox is a stand-in (window/tests/fake-vboxmanage.py) that keeps its
machines in a file, and the downloads come from a server of the test."""
import hashlib
import http.server
import json
import os
import shutil
import threading
import time

import pytest

from faketree import SESSION_HOME, fake_tool, tool_calls

USES_TOOLS = True
FAKE = os.path.join(SESSION_HOME, "vbox")
TEMPLATES = os.path.join(SESSION_HOME, "templates")
DRIVER = os.path.join(SESSION_HOME, "vboxdrv")
RELEASE = os.path.join(SESSION_HOME, "os-release")
DOWNLOADS = os.path.join(SESSION_HOME, "Downloads")
PROGRAM = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "window", "tests", "fake-vboxmanage.py")
SITE = {}         # path -> bytes, what the test's download server has
ASKED = []        # (path, Range)


class Site(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        ASKED.append((self.path, self.headers.get("Range")))
        content = SITE.get(self.path)
        if content is None:
            self.send_error(404)
            return
        start = int(self.headers["Range"].split("=")[1].rstrip("-")) if self.headers.get("Range") else 0
        if start and start >= len(content):
            self.send_error(416)
            return
        self.send_response(206 if start else 200)
        self.send_header("Content-Length", str(len(content) - start))
        self.end_headers()
        self.wfile.write(content[start:])

    def log_message(self, *a):
        pass


SERVER = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Site)
threading.Thread(target=SERVER.serve_forever, daemon=True).start()
URL = f"http://127.0.0.1:{SERVER.server_address[1]}"
SERVICE_ENV = {"COOLPILOT_VBOXMANAGE": PROGRAM, "FAKE_VBOX": FAKE, "COOLPILOT_VM_HOME": SESSION_HOME, "COOLPILOT_VBOXDRV": DRIVER, "COOLPILOT_OS_RELEASE": RELEASE,
               "COOLPILOT_VBOX_TEMPLATES": TEMPLATES, "COOLPILOT_VM_KALI_URL": f"{URL}/kali", "COOLPILOT_VM_ADDITIONS_URL": f"{URL}/virtualbox", "COOLPILOT_VM_SETTLED_MS": "0",
               "WAYLAND_DISPLAY": "wayland-test", "COOLPILOT_WAYLAND_DISPLAY": "wayland-test"}
KALI = b"kali" * 5000
ADDITIONS = b"additions" * 100
ID = "11111111-2222-3333-4444-555555555555"


def put(path, content=""):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(content if isinstance(content, bytes) else content.encode())


def sums(name, content):
    return f"{'0' * 64} *something-else.iso\n{hashlib.sha256(content).hexdigest()}  {name}\n".encode()


@pytest.fixture(autouse=True)
def virtualbox():
    shutil.rmtree(FAKE, ignore_errors=True)
    os.makedirs(FAKE)
    os.makedirs(DOWNLOADS, exist_ok=True)
    put(DRIVER)
    put(RELEASE, 'NAME="Omarchy"\nID=omarchy\nID_LIKE=arch\n')
    put(f"{TEMPLATES}/win_postinstall.cmd", "echo hello\n@@VBOX_COND_HAS_POST_INSTALL_COMMAND@@\necho custom\n")
    ASKED.clear()
    SITE.clear()
    SITE.update({"/kali/SHA256SUMS": sums("kali-linux-2026.4-installer-amd64.iso", KALI), "/kali/kali-linux-2026.4-installer-amd64.iso": KALI,
                 "/virtualbox/7.2.22/SHA256SUMS": sums("VBoxGuestAdditions_7.2.22.iso", ADDITIONS), "/virtualbox/7.2.22/VBoxGuestAdditions_7.2.22.iso": ADDITIONS})


def machine(**more):
    m = {"name": "Box", "ostype": "Debian (64-bit)", "VMState": "poweroff", "memory": 4096, "cpus": 4, "vram": 128, "graphicscontroller": "vmsvga", "accelerate3d": "off",
         "audio": "pulse", "nic1": "nat", "clipboard": "bidirectional", "draganddrop": "bidirectional", "defaultfrontend": "separate",
         "slots": {"SATA Controller-0-0": "/vm/Box.vdi", "SATA Controller-ImageUUID-0-0": "x", "SATA Controller-1-0": "emptydrive", "SATA Controller-IsEjected-1-0": "off"}, **more}
    put(f"{FAKE}/machines.json", json.dumps({"frontend": "separate", "machines": {ID: m}}))


def stored(i=ID):
    with open(f"{FAKE}/machines.json") as f:
        return json.load(f)["machines"].get(i)


def calls(*start):
    try:
        with open(f"{FAKE}/calls") as f:
            all_calls = [json.loads(line) for line in f]
    except OSError:
        return []
    return [c for c in all_calls if c[:len(start)] == list(start)]


def status(client):
    r = client.get("/api/vms")
    assert r.status_code == 200
    return r.get_json()


def ask(client, what, **body):
    return client.post(f"/api/vms/{ID}/{what}", json=body)


def refused(r, words):
    assert r.status_code == 400 and words in r.get_json()["error"], r.get_json()


def ended(client):
    for _ in range(100):
        job = status(client)["job"]
        if job["state"] != "running":
            return job
        time.sleep(0.05)
    raise AssertionError(f"still {job}")


def wanted(**more):
    return {"preset": "kali", "name": "Kali Linux", "iso": "", "memory": 1024, "cpus": 1, "disk_gb": 100, "vram": 128, "audio": "pulse", "network": "nat", "frontend": "separate", **more}


def option(call, name):
    return call[call.index(name) + 1]


# ---- what the page learns

def test_status_without_virtualbox(start_service):
    other = start_service({**SERVICE_ENV, "COOLPILOT_VBOXMANAGE": "/nonexistent"}).client
    st = other.get("/api/vms").get_json()
    assert st["available"] is False and "pacman" in st["install_command"] and "machines" not in st
    r = other.post(f"/api/vms/{ID}/start", json={})
    refused(r, "isn't installed")
    refused(other.post("/api/vms/create", json=wanted()), "isn't installed")


def test_status_of_a_bare_virtualbox(start_service):
    st = status(start_service(SERVICE_ENV).client)
    assert st["available"] and st["driver"] and st["version"] == "7.2.22" and st["machines"] == [] and st["error"] == "" and st["protect_new"] is False
    assert st["job"] == {"state": "idle", "step": "", "name": "", "error": "", "percent": None}
    assert st["host"]["adapters"] == ["eno1", "wlan0"] and st["host"]["adapter"] == "wlan0"      # the connected one
    assert st["host"]["threads"] >= st["host"]["cores"] >= 1 and st["host"]["memory"] > 0
    assert set(st["presets"]) == {"kali", "windows", "other"}
    assert all(p["frontend"] == "separate" for p in st["presets"].values())                       # safe unless someone chooses otherwise
    assert (st["presets"]["windows"]["disk_gb"], st["presets"]["kali"]["disk_gb"], st["presets"]["kali"]["network"]) == (60, 100, "bridged")


def test_a_machine(client):
    machine(VMState="running", SessionName="headless", VideoMode="1280,720,32", GuestAdditionsRunLevel=2, SnapshotName="first", SnapshotUUID="a", CurrentSnapshotUUID="b",
            **{"SnapshotName-1": "second", "SnapshotUUID-1": "b", "SnapshotDescription-1": "note"})
    m = status(client)["machines"][0]
    assert (m["id"], m["name"], m["state"], m["off"], m["window"], m["protected"]) == (ID, "Box", "running", False, False, True)
    assert (m["width"], m["height"], m["additions"], m["memory"], m["cpus"], m["disc"], m["has_drive"]) == (1280, 720, 2, 4096, 4, None, True)
    assert m["snapshots"] == [{"id": "a", "name": "first", "note": "", "current": False}, {"id": "b", "name": "second", "note": "note", "current": True}]
    d = client.get(f"/api/vms/{ID}").get_json()
    assert d == {"zoom": 100, "disk_gb": 40}


@pytest.mark.parametrize("more,safe", [({"defaultfrontend": "gui"}, False), ({"defaultfrontend": "separate"}, True), ({"defaultfrontend": "headless"}, True), ({"defaultfrontend": ""}, True),
                                       ({"defaultfrontend": "separate", "VMState": "running", "SessionName": "GUI/Qt"}, False)])
def test_who_is_protected_from_a_crash_of_the_window(client, more, safe):
    client.post("/api/vms/protect", json={"on": True})          # what an empty frontend stands for
    machine(**more)
    assert status(client)["machines"][0]["protected"] is safe


def test_installers_are_the_isos_of_the_downloads_folder(client):
    put(f"{DOWNLOADS}/Win10.iso", "x" * 9)
    put(f"{DOWNLOADS}/notes.txt")
    put(f"{DOWNLOADS}/VBoxGuestAdditions_7.2.22.iso")
    assert status(client)["installers"] == [{"path": f"{DOWNLOADS}/Win10.iso", "name": "Win10.iso", "bytes": 9}]


@pytest.mark.parametrize("release,word", [("ID=arch", "pacman"), ("ID=cachyos\nID_LIKE=arch", "pacman"), ("ID=ubuntu\nID_LIKE=debian", "apt-get"), ("ID=linuxmint\nID_LIKE=\"ubuntu debian\"", "apt-get"),
                                          ("ID=kali\nID_LIKE=debian", "apt-get"), ("ID=fedora", "rpmfusion"), ("ID=\"opensuse-tumbleweed\"\nID_LIKE=\"opensuse suse\"", "zypper"),
                                          ("ID=debian", ""), ("ID=\"rocky\"\nID_LIKE=\"rhel centos fedora\"", ""), ("ID=nixos", "")])
def test_the_install_command_of_each_distribution(client, release, word):
    put(RELEASE, release + "\n")
    command = status(client)["install_command"]
    assert (word in command) if word else command == ""


def test_setup_runs_the_command_in_a_terminal(client):
    fake_tool("xdg-terminal-exec")
    assert client.post("/api/vms/setup", json={"command": "rm -rf /"}).status_code == 200
    for _ in range(50):
        if tool_calls("xdg-terminal-exec"):
            break
        time.sleep(0.05)
    line = tool_calls("xdg-terminal-exec")[0]
    assert "sudo pacman -S --needed virtualbox" in line and "rm -rf" not in line and "trap" in line
    assert status(client)["setup"] == "running"
    os.remove(f"{SESSION_HOME}/.local/share/coolpilot/virtualbox.status")
    put(RELEASE, "ID=nixos\n")
    refused(client.post("/api/vms/setup", json={}), "virtualbox.org")


# ---- what is done with a machine

def test_start_keeps_the_machine_apart_from_its_window(client):
    machine(defaultfrontend="")
    assert ask(client, "start").status_code == 200
    assert calls("startvm") == [["startvm", ID, "--type", "separate"]]
    refused(ask(client, "start"), "running already")


def test_the_crash_prone_way_is_still_a_choice(client):
    machine()
    assert ask(client, "settings", frontend="gui", audio="alsa", accelerate3d=True).status_code == 200
    m = stored()
    assert (m["defaultfrontend"], m["audio"], m["accelerate3d"]) == ("gui", "alsa", "on")
    assert ask(client, "start").status_code == 200
    assert calls("startvm") == [["startvm", ID, "--type", "gui"]]


def test_start_needs_the_kernel_module(client):
    machine()
    os.remove(DRIVER)
    assert status(client)["driver"] is False
    refused(ask(client, "start"), "kernel module")
    assert calls("startvm") == []


def test_a_lost_window_is_opened_again(client):
    machine(VMState="running")
    assert ask(client, "window").status_code == 200
    assert calls("startvm") == [["startvm", ID, "--type", "separate"]]
    machine()
    refused(ask(client, "window"), "isn't running")


@pytest.mark.parametrize("level,words", [(0, ["acpipowerbutton"]), (2, ["shutdown"])])
def test_shut_down(client, level, words):
    machine(VMState="running", GuestAdditionsRunLevel=level)
    assert ask(client, "shutdown").status_code == 200
    assert calls("controlvm") == [["controlvm", ID, *words]] and stored()["VMState"] == "poweroff"


def test_shut_down_falls_back_to_the_power_button(client):
    machine(VMState="running", GuestAdditionsRunLevel=2)
    put(f"{FAKE}/fail", "controlvm shutdown")
    assert ask(client, "shutdown").status_code == 200
    assert [c[2] for c in calls("controlvm")] == ["shutdown", "acpipowerbutton"]


def test_pause_resume_save_reset_poweroff(client):
    machine(VMState="running")
    refused(ask(client, "resume"), "isn't paused")
    for what in ("pause", "resume", "reset", "save"):
        assert ask(client, what).status_code == 200, what
    assert [c[2] for c in calls("controlvm")] == ["pause", "resume", "reset", "savestate"]
    assert ask(client, "poweroff").status_code == 200 and calls("discardstate") == [["discardstate", ID]]     # it was saved
    refused(ask(client, "poweroff"), "isn't running")
    assert ask(client, "start").status_code == 200 and ask(client, "poweroff").status_code == 200


def test_screen_size(client):
    machine(VMState="running")
    assert ask(client, "screen", width=1600, height=900).status_code == 200
    assert calls("controlvm") == [["controlvm", ID, "setvideomodehint", "1600", "900", "32"]]
    for bad in ({"width": 10, "height": 900}, {"width": "1600", "height": 900}, {"width": 1600}, {"width": 1600.5, "height": 900}):
        refused(ask(client, "screen", **bad), "whole number")
    machine()
    refused(ask(client, "screen", width=1600, height=900), "isn't running")


def test_zoom(client):
    machine()
    assert ask(client, "zoom", percent=150).status_code == 200 and client.get(f"/api/vms/{ID}").get_json()["zoom"] == 150
    assert ask(client, "zoom", percent=100).status_code == 200 and client.get(f"/api/vms/{ID}").get_json()["zoom"] == 100
    assert calls("setextradata") == [["setextradata", ID, "GUI/ScaleFactor", "1.5"], ["setextradata", ID, "GUI/ScaleFactor"]]


def test_settings(client):
    machine()
    assert ask(client, "settings", name="New name", memory=1024, cpus=1, vram=64, network="bridged", graphics="vboxsvga", clipboard="disabled", draganddrop="hosttoguest").status_code == 200
    m = stored()
    assert (m["name"], m["memory"], m["cpus"], m["vram"], m["nic1"], m["bridgeadapter1"]) == ("New name", 1024, 1, 64, "bridged", "wlan0")
    assert (m["graphicscontroller"], m["clipboard"], m["draganddrop"]) == ("vboxsvga", "disabled", "hosttoguest")


def test_settings_that_are_refused(client):
    machine()
    for body, words in [({}, "nothing to change"), ({"cpus": 0}, "processors"), ({"cpus": 100000}, "processors"), ({"memory": 1 << 30}, "memory"), ({"memory": "4096"}, "memory"),
                        ({"audio": "x"}, "sound"), ({"network": "bridged", "adapter": "evil0"}, "bridge"), ({"adapter": "eno1"}, "bridged"), ({"name": "../x"}, "name"), ({"name": "-rf"}, "name"),
                        ({"name": "a/b"}, "name"), ({"accelerate3d": 1}, "true or false"), ({"frontend": "sdl"}, "window"), ({"firmware": "bios"}, "unknown setting"), ({"disc": "/etc/passwd"}, "no .iso")]:
        refused(ask(client, "settings", **body), words)
    assert calls("modifyvm") == []


def test_a_running_machine_changes_only_what_it_can(client):
    machine(VMState="running")
    refused(ask(client, "settings", memory=1024), "shut it down first")
    assert ask(client, "settings", clipboard="disabled").status_code == 200
    assert calls("modifyvm") == [] and calls("controlvm") == [["controlvm", ID, "clipboard", "mode", "disabled"]]
    machine(VMState="saved")
    refused(ask(client, "settings", memory=1024), "saved")


def test_the_disc_drive(client):
    machine()
    iso = f"{DOWNLOADS}/a disc.iso"
    put(iso)
    assert ask(client, "settings", disc=iso).status_code == 200
    assert status(client)["machines"][0]["disc"] == iso
    assert ask(client, "settings", disc="").status_code == 200
    assert status(client)["machines"][0]["disc"] is None


def test_a_disk_only_grows(client):
    machine()
    refused(ask(client, "settings", disk_gb=20), "only grow")
    assert ask(client, "settings", disk_gb=80).status_code == 200
    assert calls("modifymedium") == [["modifymedium", "disk", "/vm/Box.vdi", "--resize", "81920"]]
    machine(SnapshotName="s", SnapshotUUID="a", CurrentSnapshotUUID="a")
    refused(ask(client, "settings", disk_gb=100), "snapshots")


def test_snapshots(client):
    machine(VMState="running")
    refused(ask(client, "snapshot", name=" "), "name")
    refused(ask(client, "snapshot", name="--live"), "name")
    assert ask(client, "snapshot", name="before update").status_code == 200
    assert calls("snapshot") == [["snapshot", ID, "take", "before update", "--live"]]
    s = status(client)["machines"][0]["snapshots"][0]["id"]
    refused(ask(client, "restore", snapshot=s), "shut it down first")
    ask(client, "poweroff")
    refused(ask(client, "restore", snapshot="other"), "no such snapshot")
    assert ask(client, "restore", snapshot=s).status_code == 200 and ask(client, "forget", snapshot=s).status_code == 200
    assert status(client)["machines"][0]["snapshots"] == []


def test_delete_needs_the_name_and_a_machine_that_is_off(client):
    machine(VMState="running")
    refused(ask(client, "delete", name="Box"), "shut it down first")
    machine()
    refused(ask(client, "delete"), "name")
    refused(ask(client, "delete", name="Other"), "name")
    assert stored()
    assert ask(client, "delete", name="Box").status_code == 200
    assert stored() is None and calls("unregistervm") == [["unregistervm", ID, "--delete"]]


def test_protect_every_machine_by_default(client):
    assert client.post("/api/vms/protect", json={"on": True}).status_code == 200
    assert status(client)["protect_new"] is True and calls("setproperty") == [["setproperty", "defaultfrontend", "separate"]]
    client.post("/api/vms/protect", json={"on": False})
    assert status(client)["protect_new"] is False
    refused(client.post("/api/vms/protect", json={"on": 1}), "true or false")


def test_wrong_addresses(client):
    machine()
    for path in ("nothing", "Box", "../x", f"{ID}/nothing", f"{ID}/start/x", "Box/start"):
        assert client.post(f"/api/vms/{path}", json={}).status_code == 404, path
    assert client.get("/api/vms/22222222-2222-3333-4444-555555555555").status_code == 404
    assert client.get(f"/api/vms/{ID}/start").status_code == 405 and client.post("/api/vms", json={}).status_code == 405


def test_virtualboxs_own_words_are_passed_on(client):
    machine()
    put(f"{FAKE}/fail", "startvm")
    assert ask(client, "start").get_json()["error"] == "It went wrong"


# ---- making one

def test_kali_is_downloaded_checked_and_set_up(client):
    r = client.post("/api/vms/create", json=wanted(network="bridged"))
    assert r.status_code == 200 and r.get_json()["state"] == "running"
    assert ended(client)["state"] == "ok"
    iso = f"{DOWNLOADS}/kali-linux-2026.4-installer-amd64.iso"
    assert open(iso, "rb").read() == KALI and not os.path.exists(iso + ".part")
    m = status(client)["machines"][0]
    assert (m["name"], m["state"], m["disc"], m["protected"], m["memory"]) == ("Kali Linux", "running", iso, True, 1024)
    modify = calls("modifyvm")[0]
    for name, value in {"--default-frontend": "separate", "--audio-driver": "pulse", "--graphicscontroller": "vmsvga", "--firmware": "efi", "--nic1": "bridged", "--bridge-adapter1": "wlan0",
                        "--boot1": "disk", "--vram": "128"}.items():
        assert option(modify, name) == value
    assert option(calls("createmedium")[0], "--size") == str(100 * 1024)
    assert calls("startvm")[0][2:] == ["--type", "separate"]


def test_a_checked_installer_isnt_downloaded_again(client):
    put(f"{DOWNLOADS}/kali-linux-2026.4-installer-amd64.iso", KALI)
    client.post("/api/vms/create", json=wanted(start=False))
    assert ended(client)["state"] == "ok"
    assert [p for p, _ in ASKED] == ["/kali/SHA256SUMS"] and calls("startvm") == []


def test_a_download_goes_on_where_it_stopped(client):
    put(f"{DOWNLOADS}/kali-linux-2026.4-installer-amd64.iso.part", KALI[:7000])
    client.post("/api/vms/create", json=wanted())
    assert ended(client)["state"] == "ok"
    assert ASKED[-1][1] == "bytes=7000-" and open(f"{DOWNLOADS}/kali-linux-2026.4-installer-amd64.iso", "rb").read() == KALI


def test_a_damaged_download_is_thrown_away(client):
    SITE["/kali/kali-linux-2026.4-installer-amd64.iso"] = b"evil" * 5000
    client.post("/api/vms/create", json=wanted())
    job = ended(client)
    assert job["state"] == "failed" and "checksum" in job["error"]
    assert [f for f in os.listdir(DOWNLOADS) if f.startswith("kali")] == [] and calls("createvm") == []


def test_a_missing_page_is_said(client):
    SITE.clear()
    client.post("/api/vms/create", json=wanted())
    assert "could not reach" in ended(client)["error"]


def test_a_failure_removes_only_the_machine_it_made(client):
    machine()
    put(f"{FAKE}/fail", "createmedium")
    put(f"{DOWNLOADS}/x.iso")
    client.post("/api/vms/create", json=wanted(preset="other", iso=f"{DOWNLOADS}/x.iso", name="New"))
    job = ended(client)
    assert (job["state"], job["error"], job["name"]) == ("failed", "It went wrong", "New")
    assert [m["name"] for m in status(client)["machines"]] == ["Box"]


def test_a_machine_that_was_made_but_doesnt_start_stays(client):
    put(f"{FAKE}/fail", "startvm")
    put(f"{DOWNLOADS}/x.iso")
    client.post("/api/vms/create", json=wanted(preset="other", iso=f"{DOWNLOADS}/x.iso"))
    assert "did not start" in ended(client)["error"] and len(status(client)["machines"]) == 1


def test_a_name_that_is_taken(client):
    machine(name="Kali Linux")
    client.post("/api/vms/create", json=wanted())
    assert "already" in ended(client)["error"] and stored()["name"] == "Kali Linux" and calls("createvm") == []


def windows(**more):
    put(f"{DOWNLOADS}/Win10.iso")
    return wanted(preset="windows", name="Windows 10", iso=f"{DOWNLOADS}/Win10.iso", memory=2048, disk_gb=60, user="me", password="s3cret pass", **more)


def test_windows_installs_and_signs_in_by_itself(client):
    client.post("/api/vms/create", json=windows())
    assert ended(client)["state"] == "ok", status(client)["job"]
    install = calls("unattended", "install")[0]
    words = dict(a.partition("=")[::2] for a in install[3:])
    assert words["--user"] == "me" and words["--image-index"] == "3" and words["--additions-iso"] == f"{DOWNLOADS}/VBoxGuestAdditions_7.2.22.iso" and words["--hostname"] == "windows-10.local"
    assert "s3cret" not in open(f"{FAKE}/calls").read()                # never on a command line, where every user of the computer can read it
    with open(f"{FAKE}/unattended.json") as f:
        kept = json.load(f)
    assert kept["--user-password-file"] == {"text": "s3cret pass", "mode": 0o600}
    script = kept["--post-install-template"]["text"]
    assert "AutoAdminLogon" in script and "PBUTTONACTION 3" in script and script.index("AutoAdminLogon") < script.index("@@VBOX_COND_HAS_POST_INSTALL_COMMAND@@") and "echo custom" in script
    assert not os.path.exists(words["--user-password-file"]) and not os.path.exists(words["--post-install-template"])
    modify = calls("modifyvm")[0]
    assert (option(modify, "--graphicscontroller"), option(modify, "--default-frontend"), option(modify, "--paravirt-provider")) == ("vboxsvga", "separate", "hyperv")


def test_windows_on_an_older_virtualbox(client):
    put(f"{FAKE}/old")
    client.post("/api/vms/create", json=windows())
    assert ended(client)["state"] == "ok", status(client)["job"]
    with open(f"{FAKE}/unattended.json") as f:
        assert json.load(f)["--password-file"]["text"] == "s3cret pass"
    assert not any("admin-password" in a for a in calls("unattended", "install")[-1])


def test_the_files_with_the_password_go_when_windows_is_installed(client):
    client.post("/api/vms/create", json=windows())
    ended(client)
    m = status(client)["machines"][0]
    secret = f"{FAKE}/Windows 10/Unattended-{m['id']}-aux-iso.viso"
    assert m["installing"] is True and os.path.exists(secret)
    with open(f"{FAKE}/machines.json") as f:
        db = json.load(f)
    db["machines"][m["id"]]["GuestAdditionsRunLevel"] = 3
    put(f"{FAKE}/machines.json", json.dumps(db))
    for _ in range(50):
        m = status(client)["machines"][0]
        if not os.path.exists(secret):
            break
        time.sleep(0.05)
    assert not os.path.exists(secret) and m["installing"] is False
    assert status(client)["machines"][0]["disc"] is None and stored(m["id"])["slots"]["SATA Controller-2-0"] == "emptydrive"


def test_windows_without_virtualboxs_script(client):
    shutil.rmtree(TEMPLATES)
    client.post("/api/vms/create", json=windows())
    assert ended(client)["state"] == "ok" and not any("template" in a for a in calls("unattended", "install")[0])


def test_a_file_that_isnt_windows(client):
    body = windows()
    put(f"{DOWNLOADS}/other.iso")
    client.post("/api/vms/create", json={**body, "iso": f"{DOWNLOADS}/other.iso"})
    assert "isn't a Windows installer" in ended(client)["error"] and calls("createvm") == []


def test_what_create_refuses(client):
    good = windows()
    before = status(client)["job"]
    for change, words in [({"preset": "mac"}, "system"), ({"name": "a/b"}, "name"), ({"memory": 100}, "memory"), ({"memory": 1024}, "Windows needs"), ({"cpus": 0}, "processors"), ({"disk_gb": 2}, "disk"),
                          ({"iso": ""}, "installer"), ({"iso": "/nonexistent.iso"}, "no .iso"), ({"iso": "Win10.iso"}, "no .iso"), ({"user": "a b"}, "user name"), ({"user": ""}, "user name"),
                          ({"password": ""}, "password"), ({"password": "a%b"}, "password"), ({"password": 'a"&calc'}, "password"), ({"audio": "x"}, "sound"), ({"frontend": "x"}, "window")]:
        refused(client.post("/api/vms/create", json={**good, **change}), words)
    assert status(client)["job"] == before and calls("createvm") == []


def test_one_at_a_time_and_stop(client):
    gate = threading.Event()
    real = Site.do_GET

    def slow(self):
        if self.path.endswith(".iso"):
            self.send_response(200)
            self.send_header("Content-Length", str(len(KALI)))
            self.end_headers()
            self.wfile.write(KALI[:9000])
            self.wfile.flush()
            gate.wait(10)
            return
        real(self)
    Site.do_GET = slow
    try:
        client.post("/api/vms/create", json=wanted())
        for _ in range(100):
            job = status(client)["job"]
            if job["percent"]:
                break
            time.sleep(0.05)
        assert job["step"].startswith("Downloading kali") and 0 < job["percent"] < 100
        refused(client.post("/api/vms/create", json=wanted()), "already")
        client.post("/api/vms/stop", json={})
        assert ended(client)["error"].startswith("Stopped") and calls("createvm") == []
        assert os.path.exists(f"{DOWNLOADS}/kali-linux-2026.4-installer-amd64.iso.part")
    finally:
        gate.set()
        Site.do_GET = real
