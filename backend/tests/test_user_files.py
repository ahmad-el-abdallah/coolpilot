"""Files written in the user's home belong to the user, not to root."""
import os
import pwd

from coolpilot.desktop import monitors, night_light, pointer, user_files


def _as_root(monkeypatch):
    given = []
    monkeypatch.setattr(user_files.os, "geteuid", lambda: 0)
    monkeypatch.setattr(user_files.os, "chown",
                        lambda p, uid, gid, follow_symlinks=True: given.append((p, uid, gid, follow_symlinks)))
    return given


def test_new_files_folders_and_backups_are_handed_over(monkeypatch, tmp_path):
    given = _as_root(monkeypatch)
    me = pwd.getpwuid(os.getuid())
    path = str(tmp_path / ".config" / "hypr" / "x.lua")
    user_files.write(path, "one", me.pw_uid)
    copy = user_files.back_up(path, me.pw_uid)
    assert open(copy).read() == "one"
    assert [g[0] for g in given] == [str(tmp_path / ".config"), str(tmp_path / ".config/hypr"), path, copy]
    assert {g[1:] for g in given} == {(me.pw_uid, me.pw_gid, False)}


def test_every_feature_hands_its_files_over(monkeypatch, tmp_path):
    given = _as_root(monkeypatch)
    uid = os.getuid()
    monkeypatch.setattr(night_light, "_conf_path", lambda u: str(tmp_path / "hyprsunset.conf"))
    monkeypatch.setattr(night_light, "_autostart_path", lambda u: str(tmp_path / "autostart.lua"))
    night_light._write_conf(uid, {**night_light.DEFAULTS, "mode": "permanent"})
    night_light._write_autostart(uid, True)
    pointer._rewrite_block(str(tmp_path / "input.lua"), "B", "E", "x\n", uid)
    monkeypatch.setattr(monitors, "_path", lambda u: str(tmp_path / "monitors.lua"))
    monkeypatch.setattr(monitors.hyprland, "find_session", lambda: (uid, "/run"))
    monkeypatch.setattr(monitors, "_live", lambda u, r: [{"name": "DP-1"}])
    monkeypatch.setattr(monitors, "_monitor_line", lambda m, known: "line")
    monkeypatch.setattr(monitors, "describe", lambda: {})
    monkeypatch.setattr(monitors.hyprland, "hyprctl",
                        lambda *a: type("R", (), {"returncode": 0, "stdout": ""})())
    monitors.arrange([{"name": "DP-1"}])
    assert {os.path.basename(g[0]) for g in given} == {"hyprsunset.conf", "autostart.lua", "input.lua", "monitors.lua"}
