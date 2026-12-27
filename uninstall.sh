#!/usr/bin/env bash
# Remove CoolPilot (settings you applied stay until reboot; hardware resets to defaults on reboot).
set -euo pipefail
[[ $EUID -eq 0 ]] || { echo "Run with sudo: sudo ./uninstall.sh"; exit 1; }
if [[ -d /run/systemd/system ]] && command -v systemctl >/dev/null; then
  systemctl disable --now coolpilot.service coolpilot-boot.service coolpilot-resume.service 2>/dev/null || true
  rm -f /etc/systemd/system/coolpilot{,-boot,-resume}.service /etc/udev/rules.d/90-coolpilot.rules
  # leftovers from the old name, if any
  systemctl disable --now tuf-control.service tuf-control-boot.service tuf-control-resume.service 2>/dev/null || true
  rm -f /etc/systemd/system/tuf-control{,-boot,-resume}.service /etc/udev/rules.d/90-tuf-control.rules
  rm -rf /opt/tuf-control
  udevadm control --reload 2>/dev/null || true   # no udev daemon in containers
  systemctl daemon-reload
elif command -v rc-service >/dev/null; then
  rc-update del coolpilot-boot default 2>/dev/null || true
  rc-update del coolpilot default 2>/dev/null || true
  rc-service coolpilot stop 2>/dev/null || true
  rm -f /etc/init.d/coolpilot{,-boot,-resume} /etc/udev/rules.d/90-coolpilot.rules
  rm -f /usr/lib/elogind/system-sleep/coolpilot
  rm -rf /run/coolpilot
  udevadm control --reload 2>/dev/null || true   # no udev daemon in containers
fi
rm -rf /opt/coolpilot
rm -f /usr/local/bin/coolpilot
USER_HOME=$(getent passwd "${SUDO_USER:-root}" | cut -d: -f6)
rm -f "$USER_HOME/.local/share/applications/coolpilot.desktop" "$USER_HOME/.local/share/applications/tuf-control.desktop"
rm -f "$USER_HOME/.local/share/icons/hicolor/256x256/apps/coolpilot.png" "$USER_HOME/.local/share/icons/hicolor/scalable/apps/coolpilot.svg"
rm -rf "$USER_HOME/.local/share/coolpilot" "$USER_HOME/.cache/coolpilot"   # the window's cache, and what older versions kept
read -rp "Also delete saved profiles in /etc/coolpilot? [y/N] " a
[[ $a == [yY] ]] && rm -rf /etc/coolpilot
if [[ -d /var/lib/coolpilot ]]; then
  read -rp "Also delete the recordings an older version kept in /var/lib/coolpilot? [y/N] " a
  [[ $a == [yY] ]] && rm -rf /var/lib/coolpilot
fi
echo "Removed."
