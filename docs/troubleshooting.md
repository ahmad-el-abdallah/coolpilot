# Troubleshooting

| Problem | Fix |
|---|---|
| Page says "Backend unreachable" | systemd: `systemctl status coolpilot` · `journalctl -u coolpilot -n 50`. OpenRC: `rc-service coolpilot status` · `tail -n 50 /var/log/coolpilot.log` |
| Changes don't show up after `git pull` | run `sudo ./install.sh` again, then hard-reload the page (Ctrl+Shift+R) |
| CoolPilot opens in the browser instead of its own window | WebKitGTK is missing — `./install.sh --check` prints the command that installs it for your distro |
| The CoolPilot window is empty or looks wrong | use `coolpilot open --browser`, and run `/usr/bin/python3 -I /opt/coolpilot/backend/coolpilot/app_window.py http://127.0.0.1:8787/` to see the error |
| "Permission denied" when changing a setting | you're running a dev copy as a normal user — use the installed service |
| A setting shows 🔒 | the firmware locks it right now (usually on battery) — plug in the charger |
| Profile not re-applied after boot | systemd: `journalctl -u coolpilot-boot`. OpenRC: `rc-service coolpilot-boot start` and check `/var/log/coolpilot.log` |
| Fan curves reset | make sure you picked a fan mode on the Fans page — it is re-applied after reboot / sleep / mode changes |
| Settings keep changing back | another tool (asusctl, TLP, auto-cpufreq, TuneD) is managing them — see the Dashboard warning |
| Crash history only shows the current boot | systemd: the journal isn't persistent — `sudo mkdir -p /var/log/journal && sudo systemctl restart systemd-journald`. OpenRC has no such step: it's always built from CoolPilot's own black-box recordings, from the first boot after install onward |
| `python3 -m venv` fails (Debian / Ubuntu) | `sudo apt install python3-venv` |
| GPU crash test does nothing | install `glmark2`; on NVIDIA laptops make sure the NVIDIA driver is loaded (`nvidia-smi`) |
| Desktop alerts don't appear | Alerts page → *Send a test alert*. It needs a notification daemon (built into GNOME/KDE; mako, dunst or swaync on tiling desktops). Alerts that found no desktop wait up to an hour and show after you log in |
| Touchpad/mouse speed shows "Not supported on this desktop" | No desktop session was found, or it isn't one of Hyprland, Sway, GNOME, KDE Plasma or X11 (`xinput`) — log in on the desktop first; see [Input & Keyboard](../README.md#features) |
| The mouse can't reach the second display | Displays page → *Extend these displays*. It closes any hole between the displays; an arrangement saved by an older version can still have one |
| All displays are dark after a change | wait 15 seconds: it undoes itself. Otherwise `coolpilot display extend`, also over SSH |
| *Duplicate* says Sway needs wl-mirror | install the package `wl-mirror`: Sway can't duplicate a display by itself |
| Keyboard RGB doesn't change | `kbd_rgb_mode` is write-only on the firmware — CoolPilot can't read back what's set, only replay the last value it wrote. If nothing happens, the kernel likely doesn't expose this attribute on your model |
