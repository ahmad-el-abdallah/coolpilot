#!/usr/bin/env bash
# Runs inside a systemd or OpenRC container (CI): install CoolPilot like a
# user would, use it, remove it.
#   docker exec <container> bash /src/ci/distro-test.sh
set -euo pipefail
cd /src
step() { printf '\n==== %s\n' "$*"; }

if command -v systemctl >/dev/null && [[ -d /run/systemd/system ]]; then
  INIT=systemd
elif command -v rc-service >/dev/null; then
  INIT=openrc
else
  echo "neither systemd nor OpenRC found"; exit 1
fi
echo "init system: $INIT"

step "waiting for $INIT"
if [[ $INIT == systemd ]]; then
  for _ in $(seq 60); do
    s=$(systemctl is-system-running 2>/dev/null || true)
    [[ $s == running || $s == degraded ]] && break
    sleep 1
  done
  echo "systemd: $s"
else
  rc-status >/dev/null   # fails loudly if the runlevels never came up
fi

step "install.sh --check"
./install.sh --check

step "install"
SUDO_USER=tester ./install.sh
if [[ $INIT == systemd ]]; then
  systemctl is-active coolpilot.service
  systemctl is-enabled coolpilot-boot.service coolpilot-resume.service
else
  rc-service coolpilot status | grep -q started
  rc-update show default | grep -q coolpilot-boot
fi

step "the service answers on its socket, to the user it was installed for and to root, and to nobody else"
[[ -S /run/coolpilot/socket ]]
runuser -u tester -- coolpilot status
coolpilot status
if runuser -u nobody -- coolpilot status; then echo "the service answered a user it was not installed for"; exit 1; fi
if (exec 3<>/dev/tcp/127.0.0.1/8787) 2>/dev/null; then echo "something still answers on the old web port"; exit 1; fi

step "the programs are in one folder, and no Python is left"
# the wipe helper is optional: Alpine 3.20's musl headers lack STATX_MNT_ID, so it does not build there
needed="coolpilotd coolpilot-cli coolpilot-bar coolpilot-window"; [[ -e /etc/alpine-release ]] || needed="$needed coolpilot-wipe"
for f in $needed; do test -x "/opt/coolpilot/libexec/$f" || { echo "missing $f"; exit 1; }; done
[[ ! -e /opt/coolpilot/venv && ! -e /opt/coolpilot/backend && ! -e /opt/coolpilot/frontend ]]
grep -q '^Exec=/usr/local/bin/coolpilot open' /home/tester/.local/share/applications/coolpilot.desktop
if runuser -u tester -- coolpilot; then echo "a window can't open without a desktop"; exit 1; fi
# the window starts and draws without a display, through the same plugins the installed system has (no QML module may be missing)
rc=0
runuser -u tester -- env QT_QPA_PLATFORM=offscreen QT_FORCE_STDERR_LOGGING=1 timeout 10 /opt/coolpilot/libexec/coolpilot-window --socket /run/coolpilot/socket >/tmp/window.log 2>&1 || rc=$?
cat /tmp/window.log
echo "window exit status: $rc"
# still running after 10 s (124, or 143 when it ends on the signal) is what a working window does; anything else is a crash
case $rc in 0|124|143) ;; *) echo "the window ended by itself (status $rc)"; exit 1 ;; esac
if grep -qi 'module .* is not installed\|qml.*error\|is not a type\|plugin cannot be loaded' /tmp/window.log; then echo "the window printed QML errors"; exit 1; fi

step "coolpilot command"
coolpilot help
coolpilot status
coolpilot alerts
coolpilot export /tmp/settings.json
grep -q '"format": *"coolpilot-backup"' /tmp/settings.json
coolpilot import /tmp/settings.json
coolpilot alerts off && coolpilot alerts on
if coolpilot alerts test; then echo "a test alert can't be shown without a desktop"; exit 1; fi

step "the boot service runs"
if [[ $INIT == systemd ]]; then
  systemctl start coolpilot-boot.service || true   # nothing to apply on a fresh install
  journalctl -u coolpilot-boot.service -n 5 --no-pager || true
else
  rc-service coolpilot-boot start || true          # nothing to apply on a fresh install
fi

step "a clean stop is recorded (crash history with no journald)"
if [[ $INIT == openrc ]]; then
  rc-service coolpilot restart
  sleep 1
  rc-service coolpilot stop
  sqlite3 /var/lib/coolpilot/blackbox.db "SELECT COUNT(*) FROM shutdowns" | grep -qv '^0$'
  rc-service coolpilot start
fi

step "uninstall"
printf 'n\nn\n' | ./uninstall.sh
if [[ $INIT == systemd ]]; then
  if systemctl is-active --quiet coolpilot.service; then echo "service still running"; exit 1; fi
else
  if rc-service coolpilot status 2>/dev/null | grep -q started; then echo "service still running"; exit 1; fi
fi
[[ ! -e /usr/local/bin/coolpilot && ! -d /opt/coolpilot && ! -e /run/coolpilot/socket ]]
[[ -d /etc/coolpilot ]]    # kept: the user said N
echo "OK"
