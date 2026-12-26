"""Night light on Hyprland: hyprsunset's own config block, its autostart line, the daemon, and the temperature pushed to it."""
import os
import signal
import sys
import time

import faketree
from faketree import add_session, config, fake_script, tool_calls, write_config

BEGIN = "# BEGIN COOLPILOT NIGHTLIGHT (managed by CoolPilot - edits only this block) #"
END = "# END COOLPILOT NIGHTLIGHT #"
A_BEGIN = "-- BEGIN COOLPILOT NIGHTLIGHT (managed by CoolPilot - edits only this block) --"
A_END = "-- END COOLPILOT NIGHTLIGHT --"
RUNNING = os.path.join(faketree.LOGS, "sunset-running")
TEMP = os.path.join(faketree.LOGS, "sunset-temp")

OMARCHY_DEFAULT = """# Omarchy's own template
profile {
    time = 07:00
    identity = true
}

profile {
    time = 20:00
    temperature = 4000
}
"""


def home(rel):
    return os.path.join(faketree.SESSION_HOME, rel)


def read(rel):
    with open(home(rel)) as f:
        return f.read()


def sunset(running=False):
    """A Hyprland session and a fake hyprsunset: `setsid` starts it, `pkill` stops it, `pgrep` says whether it runs, and
    `hyprctl hyprsunset ...` keeps the temperature it was given."""
    add_session()
    with open(RUNNING, "w") as f:
        f.write("1\n" if running else "0\n")
    fake_script("pgrep", f'''case "$*" in
  *"-x hyprsunset") read s < "{RUNNING}"; [ "$s" = 1 ] && exit 0; exit 1;;
  *) exit 1;;
esac''')
    fake_script("pkill", f'echo 0 > "{RUNNING}"')
    fake_script("setsid", f'echo 1 > "{RUNNING}"')
    fake_script("hyprctl", f'''case "$*" in
  'hyprsunset temperature') [ -f "{TEMP}" ] && {{ read t < "{TEMP}"; echo "$t"; }};;
  'hyprsunset temperature '*) echo "$3" > "{TEMP}";;
  'hyprsunset identity') echo identity > "{TEMP}";;
esac
exit 0''')


def block(*profiles):
    body = "".join(f"profile {{\n    time = {t}\n    {what}\n}}\n" for t, what in profiles)
    return f"{BEGIN}\n{body}{END}\n"


def settings(**over):
    return {"mode": "off", "permanent_temp": 4000, "day_temp": 6500, "day_time": "07:00", "night_temp": 4000, "night_time": "20:00", **over}


def answer(**over):
    return {"available": True, "daemon_running": True, "live_temp": None, "restarted": False, **settings(), **over}


def hyprctl_calls():
    return [c for c in tool_calls("hyprctl") if c.startswith("hyprsunset")]


def test_without_a_desktop_there_is_nothing_to_switch(client):
    assert client.get("/api/nightlight").get_json() == {"available": False, "daemon_running": False, "live_temp": None, **settings()}
    r = client.post("/api/nightlight", json={"mode": "permanent", "permanent_temp": 3500})
    assert r.status_code == 400 and r.get_json()["error"] == "no Hyprland session found to apply this to"
    assert not os.path.exists(home(".config/hypr/hyprsunset.conf")) and "nightlight" not in config()


def test_permanent_starts_the_daemon_and_makes_it_start_with_the_desktop(client):
    sunset()
    d = client.post("/api/nightlight", json={"mode": "permanent", "permanent_temp": 3500}).get_json()
    assert d == answer(mode="permanent", permanent_temp=3500, live_temp=3500)
    assert read(".config/hypr/hyprsunset.conf") == block(("00:00", "temperature = 3500"))
    assert read(".config/hypr/autostart.lua") == A_BEGIN + '\no.launch_on_start("hyprsunset")\n' + A_END + "\n"
    assert tool_calls("setsid") == ["uwsm-app -- hyprsunset"]
    assert hyprctl_calls() == ["hyprsunset temperature 3500", "hyprsunset temperature", "hyprsunset temperature"]
    assert config()["nightlight"] == settings(mode="permanent", permanent_temp=3500)
    assert client.get("/api/nightlight").get_json() == {k: v for k, v in answer(mode="permanent", permanent_temp=3500, live_temp=3500).items() if k != "restarted"}


def test_a_change_while_it_runs_restarts_it_and_the_same_again_does_not(client):
    sunset(running=True)
    d = client.post("/api/nightlight", json={"mode": "permanent", "permanent_temp": 3500}).get_json()
    assert d["restarted"] is True and tool_calls("pkill") == ["-u %d -x hyprsunset" % os.getuid()] and tool_calls("setsid") == ["uwsm-app -- hyprsunset"]
    deadline = time.time() + 5   # the daemon is started on its own: the fake one says it runs a moment later (slow machines: longer)
    while time.time() < deadline and open(RUNNING).read().strip() != "1":
        time.sleep(0.05)
    d = client.post("/api/nightlight", json={"mode": "permanent", "permanent_temp": 3500}).get_json()
    assert d["restarted"] is False and len(tool_calls("pkill")) == 1 and len(tool_calls("setsid")) == 1
    d = client.post("/api/nightlight", json={"mode": "permanent", "permanent_temp": 2500}).get_json()
    assert d["restarted"] is True and d["live_temp"] == 2500 and len(tool_calls("pkill")) == 2


def test_foreign_profiles_are_commented_out_and_the_old_file_is_kept(client):
    sunset()
    os.makedirs(home(".config/hypr"))
    with open(home(".config/hypr/hyprsunset.conf"), "w") as f:
        f.write(OMARCHY_DEFAULT)
    client.post("/api/nightlight", json={"mode": "permanent", "permanent_temp": 3000})
    assert read(".config/hypr/hyprsunset.conf") == (
        "# Omarchy's own template\n# profile {\n#     time = 07:00\n#     identity = true\n# }\n\n"
        "# profile {\n#     time = 20:00\n#     temperature = 4000\n# }\n\n" + block(("00:00", "temperature = 3000")))
    backups = [n for n in os.listdir(home(".config/hypr")) if n.startswith("hyprsunset.conf.bak.")]
    assert len(backups) == 1 and open(home(".config/hypr/" + backups[0])).read() == OMARCHY_DEFAULT
    client.post("/api/nightlight", json={"mode": "permanent", "permanent_temp": 3100})   # our own block is replaced, the commented text stays
    text = read(".config/hypr/hyprsunset.conf")
    assert text.startswith("# Omarchy's own template\n# profile {") and text.count(BEGIN) == 1 and "temperature = 3100" in text


def test_schedule_writes_both_times_in_order_and_pushes_the_one_in_force(client):
    sunset()
    d = client.post("/api/nightlight", json={"mode": "schedule", "day_temp": 6000, "day_time": "06:30", "night_temp": 3200, "night_time": "21:15"}).get_json()
    assert read(".config/hypr/hyprsunset.conf") == block(("06:30", "temperature = 6000"), ("21:15", "temperature = 3200"))
    assert d["mode"] == "schedule" and d["live_temp"] in (6000, 3200)
    now = time.localtime()
    minutes = now.tm_hour * 60 + now.tm_min
    if abs(minutes - (6 * 60 + 30)) > 1 and abs(minutes - (21 * 60 + 15)) > 1:    # not at the moment the schedule changes
        assert d["live_temp"] == (3200 if minutes >= 21 * 60 + 15 or minutes < 6 * 60 + 30 else 6000)
    # the times are put in order, whichever is the "day" one
    client.post("/api/nightlight", json={"mode": "schedule", "day_time": "22:00", "night_time": "05:00"})
    assert read(".config/hypr/hyprsunset.conf") == block(("05:00", "temperature = 3200"), ("22:00", "temperature = 6000"))


def test_off_resets_the_screen_stops_the_daemon_and_removes_the_autostart(client):
    sunset()
    client.post("/api/nightlight", json={"mode": "permanent", "permanent_temp": 3500})
    d = client.post("/api/nightlight", json={"mode": "off"}).get_json()
    assert d == answer(daemon_running=False, live_temp=None, mode="off", permanent_temp=3500)
    assert read(".config/hypr/hyprsunset.conf") == f"{BEGIN}\nprofile {{\n    time = 00:00\n    identity = true\n}}\n{END}\n"
    assert read(".config/hypr/autostart.lua") == ""
    assert "hyprsunset identity" in tool_calls("hyprctl") and len(tool_calls("pkill")) == 1
    assert config()["nightlight"]["mode"] == "off"


def test_what_is_wrong_is_said(client):
    sunset()
    modes = "mode must be one of ('off', 'permanent', 'schedule')"
    temp = "%s must be between 1000 and 6500"
    cases = [
        ({"mode": "dim"}, modes),
        ({}, modes),
        ({"mode": "permanent", "permanent_temp": 999}, temp % "permanent_temp"),
        ({"mode": "permanent", "permanent_temp": 6501}, temp % "permanent_temp"),
        ({"mode": "permanent", "permanent_temp": "warm"}, temp % "permanent_temp"),
        ({"mode": "permanent", "permanent_temp": True}, temp % "permanent_temp"),
        ({"mode": "schedule", "day_temp": 7000}, temp % "day_temp"),
        ({"mode": "schedule", "night_temp": 10}, temp % "night_temp"),
        ({"mode": "schedule", "day_time": "7:00"}, "day_time must be HH:MM"),
        ({"mode": "schedule", "night_time": "24:00"}, "night_time must be HH:MM"),
        ({"mode": "schedule", "day_time": "10:00", "night_time": "10:00"}, "day and night times can't be the same"),
    ]
    for body, message in cases:
        r = client.post("/api/nightlight", json=body)
        assert (r.status_code, r.get_json()["error"]) == (400, message), body
    assert not os.path.exists(home(".config/hypr/hyprsunset.conf")) and hyprctl_calls() == []


def test_the_saved_setup_comes_back_at_boot(client, apply_boot):
    write_config(nightlight=settings(mode="permanent", permanent_temp=3300))
    sunset()
    assert apply_boot().returncode == 0
    assert read(".config/hypr/hyprsunset.conf") == block(("00:00", "temperature = 3300"))
    assert "hyprsunset temperature 3300" in tool_calls("hyprctl") and tool_calls("setsid") == ["uwsm-app -- hyprsunset"]
    assert config()["nightlight"] == settings(mode="permanent", permanent_temp=3300)


def test_nothing_happens_at_boot_when_it_is_off_or_there_is_no_desktop(client, apply_boot):
    write_config(nightlight=settings(mode="permanent", permanent_temp=3300))
    assert apply_boot().returncode == 0     # no session: not an error
    assert not os.path.exists(home(".config/hypr/hyprsunset.conf"))
    write_config(nightlight=settings(mode="off"))
    sunset()
    assert apply_boot().returncode == 0 and hyprctl_calls() == []


def test_a_restored_backup_switches_the_night_light_when_there_is_a_desktop(client):
    write_config(nightlight=settings(mode="permanent", permanent_temp=3500))
    data = client.get("/api/backup").get_json()
    os.remove(os.path.join(faketree.CONF, "config.json"))
    sunset()
    r = client.post("/api/backup/restore", json={"data": data}).get_json()
    assert r["warnings"] == [] and r["results"]["nightlight"] == "ok"
    assert read(".config/hypr/hyprsunset.conf") == block(("00:00", "temperature = 3500")) and "hyprsunset temperature 3500" in tool_calls("hyprctl")
    assert config()["nightlight"]["mode"] == "permanent" and config()["nightlight"]["permanent_temp"] == 3500


def test_the_daemon_keeps_running_after_the_program_that_started_it_has_ended(client, apply_boot):
    """`--apply` starts hyprsunset in the user's session and exits; the daemon must not go with it (nor when the service is stopped)."""
    write_config(nightlight=settings(mode="permanent", permanent_temp=3300))
    sunset()
    pid_file = os.path.join(faketree.LOGS, "sunset-pid")
    path = os.path.join(faketree.BIN, "setsid")
    with open(path, "w") as f:   # a program that stays: records its process id, says it runs, and waits
        f.write(f"#!{sys.executable} -I\nimport os, time\nopen({pid_file!r}, 'w').write(str(os.getpid()))\nopen({RUNNING!r}, 'w').write('1')\ntime.sleep(60)\n")
    os.chmod(path, 0o755)
    try:
        assert apply_boot().returncode == 0
        deadline = time.time() + 5
        while not os.path.exists(pid_file) and time.time() < deadline:
            time.sleep(0.05)
        pid = int(open(pid_file).read())
        time.sleep(0.3)
        os.kill(pid, 0)   # still there: raises if it is not
        # and it is in a session of its own, so a signal to the service's group doesn't reach it
        assert os.getsid(pid) == pid or os.getsid(pid) != os.getsid(0)
    finally:
        try:
            os.kill(int(open(pid_file).read()), signal.SIGKILL)
        except (OSError, ValueError):
            pass
