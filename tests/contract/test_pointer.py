"""Touchpad and mouse speed on each desktop, and Hyprland's input.lua. A fake desktop: fake programs that log what they were asked."""
import json
import os

import pytest

import faketree
from faketree import add_session, fake_script, tool_calls

SERVICE_ENV = {"COOLPILOT_X11_CONF": os.path.join(faketree.SESSION_HOME, "x11-pointer.conf")}

HYPR_BEGIN = "-- BEGIN COOLPILOT POINTER (managed by CoolPilot - edits only this block) --"
HYPR_END = "-- END COOLPILOT POINTER --"
SWAY_BEGIN = "# BEGIN COOLPILOT POINTER (managed by CoolPilot - edits only this block) #"
SWAY_END = "# END COOLPILOT POINTER #"


def home(rel):
    return os.path.join(faketree.SESSION_HOME, rel)


def read(rel):
    with open(home(rel)) as f:
        return f.read()


def q(v):
    return "'" + (v if isinstance(v, str) else json.dumps(v)).replace("'", "'\\''") + "'"


def running(*names):
    """A fake pgrep: those programs are running."""
    cases = "\n".join(f"  '-u {os.getuid()} -x {n}') exit 0;;" for n in names)
    fake_script("pgrep", f'case "$*" in\n{cases}\n  *) exit 1;;\nesac')


def hyprland(devices=None, option=0.0, reload_ok=True, errors=""):
    add_session()
    devices = devices if devices is not None else {"mice": [{"name": "elan-touchpad"}, {"name": "logitech-mouse"}, {"name": "ps2-touchpad"}]}
    return fake_script("hyprctl", f"""case "$1 $2" in
  '-j devices') printf '%s\\n' {q(devices)};;
  '-j getoption') printf '%s\\n' {q({"float": option})};;
  'reload ') exit {0 if reload_ok else 1};;
  'configerrors ') printf '%s\\n' {q(errors)};;
  *) exit 1;;
esac""")


def test_no_desktop_no_pointer(client):
    d = client.get("/api/pointer").get_json()
    empty = {"available": False, "value": None, "min": -1.0, "max": 1.0}
    assert d == {"desktop": None, "touchpad": empty, "mouse": empty}
    r = client.post("/api/pointer/mouse", json={"value": 0.5})
    assert r.status_code == 400 and r.get_json()["error"] == "no desktop session found to apply this to"


def test_hyprland_reads_the_global_value_until_one_is_saved(client):
    hyprland(option=0.25)
    d = client.get("/api/pointer").get_json()
    assert d["desktop"] == "hyprland"
    assert d["touchpad"] == {"available": True, "value": 0.25, "min": -1.0, "max": 1.0} and d["mouse"]["value"] == 0.25


def test_hyprland_set_writes_a_marked_block_and_reloads(client):
    hyprland()
    os.makedirs(home(".config/hypr"))
    with open(home(".config/hypr/input.lua"), "w") as f:
        f.write("hl.config({ input = { kb_layout = 'us' } })")   # no newline at the end: the block must start on its own line
    d = client.post("/api/pointer/touchpad", json={"value": -0.3}).get_json()
    assert d["touchpad"]["value"] == -0.3 and d["mouse"]["value"] == 0.0
    assert read(".config/hypr/input.lua") == ("hl.config({ input = { kb_layout = 'us' } })\n\n" + HYPR_BEGIN + "\n"
                                              'hl.device({ name = "elan-touchpad", sensitivity = -0.3 })\n' + HYPR_END + "\n")
    d = client.post("/api/pointer/mouse", json={"value": 1}).get_json()
    assert d["mouse"]["value"] == 1.0
    d = client.post("/api/pointer/touchpad", json={"value": "0.5"}).get_json()    # a number in text is fine
    assert read(".config/hypr/input.lua").endswith(HYPR_BEGIN + "\n" 'hl.device({ name = "elan-touchpad", sensitivity = 0.5 })\n'
                                                  'hl.device({ name = "logitech-mouse", sensitivity = 1.0 })\n' + HYPR_END + "\n")
    assert tool_calls("hyprctl").count("reload") == 3


def test_hyprland_set_says_when_it_could_not_reload_or_find_the_device(client):
    hyprland(reload_ok=False)
    r = client.post("/api/pointer/mouse", json={"value": 0.1})
    assert r.status_code == 400 and r.get_json()["error"] == "saved, but Hyprland didn't reload - it will apply next login"
    faketree.reset()
    hyprland(devices={"mice": []})
    r = client.post("/api/pointer/mouse", json={"value": 0.1})
    assert r.status_code == 400 and r.get_json()["error"] == "no mouse device found"


def test_pointer_input_is_checked(client):
    hyprland()
    expect = [
        ("mouse", {}, "missing 'value'"),
        ("mouse", {"value": 1.5}, "sensitivity must be between -1.0 and 1.0"),
        ("mouse", {"value": -1.01}, "sensitivity must be between -1.0 and 1.0"),
        ("mouse", {"value": "fast"}, "could not convert string to float: 'fast'"),
        ("mouse", {"value": None}, "float() argument must be a string or a real number, not 'NoneType'"),
        ("keyboard", {"value": 0.5}, "unknown kind 'keyboard'"),
    ]
    for kind, body, message in expect:
        r = client.post(f"/api/pointer/{kind}", json=body)
        assert (r.status_code, r.get_json()["error"]) == (400, message), (kind, body)
    assert "reload" not in tool_calls("hyprctl")


def test_sway_keeps_each_device_in_its_own_block(client):
    add_session(hypr=False)
    running("sway")
    inputs = [{"type": "touchpad", "identifier": "1739:0:Touchpad"}, {"type": "pointer", "identifier": "1133:0:Mouse"}, {"type": "keyboard", "identifier": "k"}]
    fake_script("swaymsg", f"""case "$*" in\n  '-t get_inputs -r') printf '%s\\n' {q(inputs)};;\n  reload) exit 0;;\n  *) exit 1;;\nesac""")
    d = client.get("/api/pointer").get_json()
    assert d["desktop"] == "sway" and d["touchpad"]["available"] is False   # nothing saved yet: Sway can't tell
    client.post("/api/pointer/touchpad", json={"value": 0.4})
    d = client.post("/api/pointer/mouse", json={"value": -0.5}).get_json()
    assert d["touchpad"]["value"] == 0.4 and d["mouse"]["value"] == -0.5
    assert read(".config/sway/config") == (SWAY_BEGIN + "\n" 'input "1739:0:Touchpad" {\n  pointer_accel 0.4\n  accel_profile flat\n}\n'
                                           'input "1133:0:Mouse" {\n  pointer_accel -0.5\n  accel_profile flat\n}\n' + SWAY_END + "\n")
    assert tool_calls("swaymsg").count("reload") == 2


def test_gnome_asks_gsettings(client):
    add_session(hypr=False)
    running("gnome-shell")
    fake_script("gsettings", """case "$1" in\n  get) echo 0.25;;\n  set) exit 0;;\n  *) exit 1;;\nesac""")
    d = client.get("/api/pointer").get_json()
    assert d["desktop"] == "gnome" and d["touchpad"]["value"] == 0.25 and d["mouse"]["value"] == 0.25
    client.post("/api/pointer/touchpad", json={"value": 0.5})
    assert "set org.gnome.desktop.peripherals.touchpad speed 0.5" in tool_calls("gsettings")
    client.post("/api/pointer/mouse", json={"value": -1})
    assert "set org.gnome.desktop.peripherals.mouse speed -1.0" in tool_calls("gsettings")


def test_kde_writes_kcminputrc_and_tells_kwin(client):
    add_session(hypr=False)
    running("plasmashell")
    fake_script("kwriteconfig6", "exit 0")
    fake_script("kreadconfig6", "echo -0.2")
    fake_script("qdbus", "exit 0")
    d = client.get("/api/pointer").get_json()
    assert d["desktop"] == "kde" and d["mouse"]["value"] == -0.2
    client.post("/api/pointer/mouse", json={"value": 0.6})
    assert "--file kcminputrc --group Mouse --key XLbInptAccelSpeed 0.6" in tool_calls("kwriteconfig6")
    assert "org.kde.KWin /KWin reconfigure" in tool_calls("qdbus")


def test_x11_sets_the_device_and_remembers_it_for_the_next_start(client):
    add_session(hypr=False)
    running("Xorg")
    fake_script("xinput", """case "$1" in
  list) [ "$2" = '--name-only' ] && printf 'Virtual core pointer\\nAT keyboard\\nELAN Touchpad\\nUSB Mouse\\n' ;;
  list-props) echo '	libinput Accel Speed (330):	0.35';;
  set-prop) exit 0;;
esac""")
    d = client.get("/api/pointer").get_json()
    assert d["desktop"] == "x11" and d["touchpad"]["value"] == 0.35 and d["mouse"]["value"] == 0.35
    client.post("/api/pointer/touchpad", json={"value": -0.1})
    assert "set-prop ELAN Touchpad libinput Accel Speed -0.1" in tool_calls("xinput")
    assert read("x11-pointer.conf") == ("# BEGIN COOLPILOT POINTER (managed by CoolPilot - edits only this block) #\n"
                                        'Section "InputClass"\n  Identifier "CoolPilot ELAN Touchpad"\n  MatchProduct "ELAN Touchpad"\n'
                                        '  Driver "libinput"\n  Option "AccelSpeed" "-0.1"\nEndSection\n# END COOLPILOT POINTER #\n')


# A device names itself: these names would end the quotes they are written between and add lines of their own.
UNSAFE_NAMES = ['x" }) os.execute("true") --', "x\\", 'x"\nEndSection']
UNSAFE = "the mouse's name has characters that can't be written into a config file safely"


@pytest.mark.parametrize("name", UNSAFE_NAMES)
def test_hyprland_refuses_a_device_name_that_could_add_code(client, name):
    hyprland(devices={"mice": [{"name": name}, {"name": "elan-touchpad"}]})
    r = client.post("/api/pointer/mouse", json={"value": 0.5})
    assert (r.status_code, r.get_json()["error"]) == (400, UNSAFE)
    assert not os.path.exists(home(".config/hypr/input.lua")) and "reload" not in tool_calls("hyprctl")
    assert client.post("/api/pointer/touchpad", json={"value": 0.5}).status_code == 200    # the other device still works


@pytest.mark.parametrize("name", UNSAFE_NAMES)
def test_sway_refuses_a_device_name_that_could_add_lines(client, name):
    add_session(hypr=False)
    running("sway")
    inputs = [{"type": "pointer", "identifier": name}]
    fake_script("swaymsg", f"""case "$*" in\n  '-t get_inputs -r') printf '%s\\n' {q(inputs)};;\n  reload) exit 0;;\n  *) exit 1;;\nesac""")
    r = client.post("/api/pointer/mouse", json={"value": 0.5})
    assert (r.status_code, r.get_json()["error"]) == (400, UNSAFE)
    assert not os.path.exists(home(".config/sway/config")) and "reload" not in tool_calls("swaymsg")


def test_x11_refuses_a_device_name_that_could_add_lines(client):
    add_session(hypr=False)
    running("Xorg")
    fake_script("xinput", """case "$1" in\n  list) printf '%s\\n' 'Evil" Driver "x';;\n  *) exit 0;;\nesac""")
    r = client.post("/api/pointer/mouse", json={"value": 0.5})
    assert (r.status_code, r.get_json()["error"]) == (400, UNSAFE)
    assert not os.path.exists(home("x11-pointer.conf")) and "set-prop" not in " ".join(tool_calls("xinput"))


def test_input_lua_is_only_for_hyprland(client):
    assert client.get("/api/pointer/input-lua").get_json() == {"available": False, "content": None, "path": None}
    r = client.post("/api/pointer/input-lua", json={"content": "x"})
    assert r.status_code == 400 and r.get_json()["error"] == "no Hyprland session found to apply this to"
    add_session(hypr=False)
    running("gnome-shell")
    fake_script("gsettings", "exit 0")
    assert client.get("/api/pointer/input-lua").get_json()["available"] is False


def test_input_lua_is_read_replaced_with_a_backup_and_restored_when_it_has_errors(client):
    hyprland()
    path = home(".config/hypr/input.lua")
    assert client.get("/api/pointer/input-lua").get_json() == {"available": False, "content": None, "path": path}
    os.makedirs(os.path.dirname(path))
    with open(path, "w") as f:
        f.write("-- old\n")
    assert client.get("/api/pointer/input-lua").get_json() == {"available": True, "content": "-- old\n", "path": path}
    r = client.post("/api/pointer/input-lua", json={"content": "-- new\n"})
    assert r.status_code == 200
    d = r.get_json()
    assert d["available"] is True and d["content"] == "-- new\n" and d["path"] == path
    assert d["backup"].startswith(path + ".bak.") and open(d["backup"]).read() == "-- old\n"
    for bad in ({"content": ""}, {"content": "  \n"}, {}):
        r = client.post("/api/pointer/input-lua", json=bad)
        assert r.status_code == 400 and r.get_json()["error"] == "input.lua can't be empty"
    # a file that Hyprland reports errors for is not kept
    faketree.reset()
    hyprland(errors="line 3: unexpected symbol")
    os.makedirs(os.path.dirname(path))
    with open(path, "w") as f:
        f.write("-- good\n")
    # the errors are the same before and after, so they are not the new file's fault
    assert client.post("/api/pointer/input-lua", json={"content": "-- other\n"}).status_code == 200


def test_input_lua_with_new_errors_is_rolled_back(client):
    path = home(".config/hypr/input.lua")
    add_session()
    state = os.path.join(faketree.LOGS, "errors-now")
    fake_script("hyprctl", f"""case "$1" in
  reload) echo broken > "{state}";;
  configerrors) [ -f "{state}" ] && echo 'input.lua:1: bad' ;;
esac
exit 0""")
    os.makedirs(os.path.dirname(path))
    with open(path, "w") as f:
        f.write("-- good\n")
    r = client.post("/api/pointer/input-lua", json={"content": "-- broken\n"})
    assert r.status_code == 400
    assert r.get_json()["error"] == "that input.lua has a problem, so it wasn't applied - your previous file was restored (input.lua:1: bad)"
    assert open(path).read() == "-- good\n"


def test_a_linked_input_lua_is_followed_and_the_link_stays(client):
    """Dotfiles kept in a git folder and linked into ~/.config work: the file behind the link is the one that changes."""
    hyprland()
    real = home("dotfiles/input.lua")
    os.makedirs(os.path.dirname(real))
    with open(real, "w") as f:
        f.write("-- mine\n")
    os.makedirs(home(".config/hypr"))
    link = home(".config/hypr/input.lua")
    os.symlink(real, link)
    assert client.get("/api/pointer/input-lua").get_json()["content"] == "-- mine\n"
    client.post("/api/pointer/mouse", json={"value": 0.2})
    assert os.path.islink(link) and open(real).read().startswith("-- mine\n") and "sensitivity = 0.2" in open(real).read()
    r = client.post("/api/pointer/input-lua", json={"content": "-- replaced\n"})
    assert r.status_code == 200 and os.path.islink(link) and open(real).read() == "-- replaced\n"
    assert os.path.exists(r.get_json()["backup"])
