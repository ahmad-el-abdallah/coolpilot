#!/usr/bin/env bash
# Install / update CoolPilot.
#
#   sudo ./install.sh          install or update
#   ./install.sh --check       only check this system (no changes, no root needed)
#   sudo ./install.sh --no-window    don't install WebKitGTK; CoolPilot then opens in your browser
#
# Works on any systemd distro (Arch, Debian/Ubuntu, Fedora, openSUSE, ...) and
# any OpenRC distro (Alpine, Gentoo, Artix, Devuan, ...).
set -euo pipefail

SRC=$(cd "$(dirname "$0")" && pwd)
DEST=/opt/coolpilot
PORT=8787
CHECK_ONLY=false
WANT_WINDOW=true
for arg in "$@"; do
  case $arg in
    --check) CHECK_ONLY=true ;;
    --no-window) WANT_WINDOW=false ;;
    *) echo "unknown option: $arg (use --check or --no-window)"; exit 1 ;;
  esac
done

red() { printf '\e[31m%s\e[0m\n' "$*"; }
yel() { printf '\e[33m%s\e[0m\n' "$*"; }
grn() { printf '\e[32m%s\e[0m\n' "$*"; }
ok() { grn "  ✓ $*"; }
warn() { yel "  ! $*"; }
bad() { red "  ✗ $*"; }

# ------------------------------------------------------------------ who / which distro
if $CHECK_ONLY; then
  USER_NAME=${SUDO_USER:-$(id -un)}
else
  [[ $EUID -eq 0 ]] || { echo "Run with sudo:  sudo ./install.sh     (or ./install.sh --check to only check)"; exit 1; }
  USER_NAME=${SUDO_USER:?run via sudo from your normal user, not from a root shell}
fi
USER_HOME=$(getent passwd "$USER_NAME" | cut -d: -f6)
USER_GROUP=$(id -gn "$USER_NAME")

DISTRO=unknown
if [[ -r /etc/os-release ]]; then
  # shellcheck disable=SC1091
  . /etc/os-release
  case " ${ID:-} ${ID_LIKE:-} " in
    *" arch "*) DISTRO=arch ;;
    *" debian "*|*" ubuntu "*) DISTRO=debian ;;
    *" fedora "*|*" rhel "*) DISTRO=fedora ;;
    *" suse "*|*" opensuse "*) DISTRO=suse ;;
    *" alpine "*) DISTRO=alpine ;;
    *" gentoo "*) DISTRO=gentoo ;;
  esac
fi
# what the CoolPilot window needs: GTK 3, WebKitGTK and their Python bindings
case "$DISTRO" in
  arch)   WINDOW_PKGS=(python-gobject webkit2gtk-4.1) ;;
  debian) WINDOW_PKGS=(python3-gi gir1.2-gtk-3.0 gir1.2-webkit2-4.1) ;;
  fedora) WINDOW_PKGS=(python3-gobject gtk3 webkit2gtk4.1) ;;
  suse)   WINDOW_PKGS=(python3-gobject python3-gobject-Gdk typelib-1_0-Gtk-3_0 typelib-1_0-WebKit2-4_1) ;;
  alpine) WINDOW_PKGS=(py3-gobject3 gtk+3.0 webkit2gtk-4.1) ;;
  *)      WINDOW_PKGS=() ;;   # Gentoo would compile WebKit for hours: only a hint
esac
hint() {  # hint <what> : distro-specific install command
  case "$DISTRO:$1" in
    arch:python)   echo "sudo pacman -S --needed python" ;;
    debian:python) echo "sudo apt install python3 python3-venv" ;;
    fedora:python) echo "sudo dnf install python3" ;;
    suse:python)   echo "sudo zypper install python311" ;;
    alpine:python) echo "sudo apk add python3" ;;
    gentoo:python) echo "sudo emerge dev-lang/python" ;;
    arch:tools)    echo "sudo pacman -S --needed stress-ng glmark2" ;;
    debian:tools)  echo "sudo apt install stress-ng glmark2" ;;
    fedora:tools)  echo "sudo dnf install stress-ng glmark2" ;;
    suse:tools)    echo "sudo zypper install stress-ng glmark2" ;;
    alpine:tools)  echo "sudo apk add stress-ng glmark2" ;;
    gentoo:tools)  echo "sudo emerge sys-apps/stress-ng media-libs/glmark2" ;;
    arch:window)   echo "sudo pacman -S --needed ${WINDOW_PKGS[*]}" ;;
    debian:window) echo "sudo apt install ${WINDOW_PKGS[*]}" ;;
    fedora:window) echo "sudo dnf install ${WINDOW_PKGS[*]}" ;;
    suse:window)   echo "sudo zypper install ${WINDOW_PKGS[*]}" ;;
    alpine:window) echo "sudo apk add ${WINDOW_PKGS[*]}" ;;
    gentoo:window) echo "sudo emerge dev-python/pygobject net-libs/webkit-gtk:4.1   (with USE=introspection; this compiles for a long time)" ;;
    *:window)      echo "install WebKitGTK 4.1 for GTK 3 and PyGObject with your package manager" ;;
    *:python)      echo "install Python 3.9+ with the venv module" ;;
    *:tools)       echo "install stress-ng and glmark2 with your package manager" ;;
  esac
}

echo "==> Checking this system (${PRETTY_NAME:-unknown distro}, user $USER_NAME)"
FATAL=0

# ------------------------------------------------------------------ init system
INIT=unknown
if [[ -d /run/systemd/system ]] && command -v systemctl >/dev/null; then
  INIT=systemd; ok "systemd"
elif command -v rc-service >/dev/null && command -v rc-update >/dev/null; then
  INIT=openrc; ok "OpenRC"
else
  bad "systemd or OpenRC is required (services for the web panel and boot re-apply)"; FATAL=1
fi

# ------------------------------------------------------------------ Python 3.9+ with venv
PYTHON=
for c in python3.14 python3.13 python3.12 python3.11 python3.10 python3.9 python3 /usr/bin/python3; do
  p=$(command -v "$c" 2>/dev/null) || continue
  [[ $p == "$USER_HOME"/* ]] && continue  # the service must not depend on a user-installed Python
  if "$p" -c 'import sys, venv, ensurepip; sys.exit(sys.version_info < (3, 9))' 2>/dev/null; then
    PYTHON=$p; break
  fi
done
if [[ -n $PYTHON ]]; then
  ok "Python $("$PYTHON" -c 'import platform; print(platform.python_version())') ($PYTHON)"
else
  bad "Python 3.9+ with the venv module not found  →  $(hint python)"; FATAL=1
fi

# ------------------------------------------------------------------ Node (optional: UI is prebuilt)
node_ok() {  # node version >= 20.19 (and not 21 / 22.0-22.11), what Vite needs
  "$1" -e 'const [a,b]=process.versions.node.split(".").map(Number);
           process.exit((a==20&&b>=19)||(a==22&&b>=12)||a>=23?0:1)' 2>/dev/null
}
NODE_BIN=
as_user() { if [[ $EUID -eq 0 ]]; then runuser -u "$USER_NAME" -- "$@"; else "$@"; fi; }
for d in $(as_user bash -lc 'dirname "$(command -v node)"' 2>/dev/null) \
         /usr/local/bin /usr/bin \
         $(ls -d "$USER_HOME"/.local/share/mise/installs/node/*/bin "$USER_HOME"/.nvm/versions/node/*/bin \
                 "$USER_HOME"/.local/share/fnm/node-versions/*/installation/bin "$USER_HOME"/.volta/bin \
                 "$USER_HOME"/.asdf/installs/nodejs/*/bin 2>/dev/null | sort -rV); do
  if [[ -x $d/node && -x $d/npm ]] && node_ok "$d/node"; then NODE_BIN=$d; break; fi
done
if [[ -n $NODE_BIN ]]; then
  ok "Node $("$NODE_BIN/node" -v) — the UI will be rebuilt from source"
elif [[ -f $SRC/frontend/dist/index.html ]]; then
  ok "prebuilt UI found (Node 20.19+ only needed if you change the UI)"
else
  bad "no prebuilt UI and no Node 20.19+/22.12+ to build it — install Node from https://nodejs.org"; FATAL=1
fi

# ------------------------------------------------------------------ the CoolPilot window (optional: a browser works too)
window_ok() { /usr/bin/python3 -I "$SRC/backend/coolpilot/app_window.py" --check >/dev/null 2>&1; }
if window_ok; then ok "CoolPilot window (WebKitGTK)"
elif $WANT_WINDOW && ((${#WINDOW_PKGS[@]})); then warn "WebKitGTK for the CoolPilot window is missing — the installer adds it (${WINDOW_PKGS[*]})"
else warn "no WebKitGTK — CoolPilot will open in your browser. For its own window:  $(hint window)"; fi

# ------------------------------------------------------------------ the laptop
if [[ -e /sys/firmware/acpi/platform_profile ]]; then ok "performance modes (platform_profile)"; else warn "no platform_profile — performance mode switching unavailable"; fi
if [[ -d /sys/class/firmware-attributes/asus-armoury ]]; then ok "ASUS power limits (asus-armoury)"
else warn "no asus-armoury driver — CPU/GPU power limits will show as not supported (needs a newer kernel)"; fi
if grep -qx asus_custom_fan_curve /sys/class/hwmon/hwmon*/name 2>/dev/null; then ok "custom fan curves"; else warn "no ASUS custom fan curves on this kernel/model"; fi
if [[ ! -d /sys/devices/platform/asus-nb-wmi ]]; then warn "asus-nb-wmi not loaded — is this an ASUS laptop?"; fi

# ------------------------------------------------------------------ optional tools
missing=()
for t in stress-ng glmark2; do command -v "$t" >/dev/null || missing+=("$t"); done
if ((${#missing[@]})); then warn "optional, for crash tests: ${missing[*]}  →  $(hint tools)"; else ok "crash-test tools (stress-ng, glmark2)"; fi
command -v powerprofilesctl >/dev/null && ok "powerprofilesctl" || warn "powerprofilesctl not found — performance mode is written directly"

# ------------------------------------------------------------------ Docker
if command -v docker >/dev/null; then
  ok "Docker CLI found"
  if [[ $INIT == systemd ]] && systemctl is-active --quiet docker 2>/dev/null; then
    ok "Docker daemon running (systemd)"
  elif [[ $INIT == openrc ]] && rc-service docker status 2>/dev/null | grep -q started; then
    ok "Docker daemon running (OpenRC)"
  else
    warn "Docker daemon not running — start with: sudo systemctl start docker (or rc-service docker start)"
  fi
  if [[ -S /var/run/docker.sock ]]; then
    ok "Docker socket accessible at /var/run/docker.sock"
  else
    warn "Docker socket not found at /var/run/docker.sock — Docker management will not work"
  fi
else
  warn "Docker not installed — Docker management will be unavailable"
fi

# ------------------------------------------------------------------ conflicting tools
is_running() {
  if [[ $INIT == systemd ]]; then systemctl is-active --quiet "$1" 2>/dev/null
  else rc-service "$1" status 2>/dev/null | grep -q started; fi
}
for u in asusd tlp auto-cpufreq tuned laptop-mode; do
  if is_running "$u"; then
    warn "$u is running and manages some of the same settings — it may undo changes (the app will show a warning)"
  fi
done
if [[ $INIT == systemd && ! -d /var/log/journal ]]; then
  warn "journal isn't persistent — crash history only shows the current boot  →  sudo mkdir -p /var/log/journal && sudo systemctl restart systemd-journald"
fi

if ((FATAL)); then red "==> Can't install until the ✗ items above are fixed."; exit 1; fi
if $CHECK_ONLY; then grn "==> This system can run CoolPilot. Install with:  sudo ./install.sh"; exit 0; fi

# ================================================================== install
if [[ -n $NODE_BIN ]]; then
  echo "==> Building the UI (as $USER_NAME)"
  if ! runuser -u "$USER_NAME" -- env PATH="$NODE_BIN:$PATH" HOME="$USER_HOME" \
       bash -c "cd '$SRC/frontend' && npm install --no-audit --no-fund && npm run build"; then
    [[ -f $SRC/frontend/dist/index.html ]] || { red "UI build failed and no prebuilt UI exists"; exit 1; }
    warn "UI build failed — using the prebuilt one"
  fi
fi

# ------------------------------------------------------------------ migrate from the old name (tuf-control)
if [[ -e /etc/systemd/system/tuf-control.service || -d /opt/tuf-control || -d /etc/tuf-control ]]; then
  echo "==> Migrating from the old name (tuf-control → coolpilot)"
  systemctl disable --now tuf-control.service tuf-control-boot.service tuf-control-resume.service 2>/dev/null || true
  rm -f /etc/systemd/system/tuf-control{,-boot,-resume}.service /etc/udev/rules.d/90-tuf-control.rules
  rm -rf /opt/tuf-control
  rm -f "$USER_HOME/.local/share/applications/tuf-control.desktop"
  if [[ -d /etc/tuf-control && ! -e /etc/coolpilot ]]; then
    mv /etc/tuf-control /etc/coolpilot   # saved profiles, Stability setup, token
  elif [[ -d /etc/tuf-control ]]; then
    warn "/etc/coolpilot already exists — left the old /etc/tuf-control in place (delete it if you don't need it)"
  fi
  systemctl daemon-reload
fi

echo "==> Copying the app to $DEST"
mkdir -p "$DEST/frontend"
rm -rf "$DEST/backend" "$DEST/frontend/dist"
cp -r "$SRC/backend" "$DEST/backend"
rm -rf "$DEST/backend/.venv" "$DEST/backend/tests" "$DEST/backend/.pytest_cache"
find "$DEST/backend" -name __pycache__ -prune -exec rm -rf {} +
cp -r "$SRC/frontend/dist" "$DEST/frontend/dist"

echo "==> Python environment ($PYTHON)"
if [[ ! -x $DEST/venv/bin/python ]] || ! "$DEST/venv/bin/python" -c 'import sys; sys.exit(sys.version_info < (3, 9))' 2>/dev/null; then
  rm -rf "$DEST/venv"
  "$PYTHON" -m venv "$DEST/venv"
fi
"$DEST/venv/bin/python" -m pip install --quiet --disable-pip-version-check --upgrade "flask>=3.0" "waitress>=3.0" "docker>=7.0"
command -v restorecon >/dev/null && restorecon -R "$DEST" 2>/dev/null || true   # SELinux (Fedora)

# The "Wipe files" page runs a small C++ helper as the desktop user (never as root). It is built
# here when CMake and Qt 6 are present; without it CoolPilot works and the page says it isn't installed.
echo "==> Wipe files helper (optional)"
rm -f "$DEST/libexec/coolpilot-wipe"
if command -v cmake >/dev/null && command -v g++ >/dev/null && [[ -d $SRC/wipe ]]; then
  WIPE_BUILD=$(as_user mktemp -d)   # the user builds it, so the folder is theirs
  if as_user bash -c "cmake -S '$SRC/wipe' -B '$WIPE_BUILD' -DCMAKE_BUILD_TYPE=Release >'$WIPE_BUILD/log' 2>&1 && cmake --build '$WIPE_BUILD' --target coolpilot-wipe -j\"\$(nproc)\" >>'$WIPE_BUILD/log' 2>&1"; then
    install -D -m 755 "$WIPE_BUILD/coolpilot-wipe" "$DEST/libexec/coolpilot-wipe"
    ok "built coolpilot-wipe"
  else
    warn "could not build the wipe helper (needs cmake, g++ and Qt 6 base); the Wipe files page stays off. Log: $WIPE_BUILD/log"
    WIPE_BUILD=""
  fi
  [[ -n ${WIPE_BUILD:-} ]] && rm -rf "$WIPE_BUILD"
else
  warn "cmake or g++ not found: the Wipe files page stays off (install cmake, a C++ compiler and Qt 6 base, then run this again)"
fi

# `coolpilot bar` runs every few seconds in a status bar. In C++ it costs a few milliseconds instead of
# starting Python each time. Built under the same condition as the wipe helper; without it the
# `coolpilot` command below falls back to the Python one, which prints the same.
echo "==> Status bar command (optional)"
rm -f "$DEST/libexec/coolpilot-bar"
if command -v cmake >/dev/null && command -v g++ >/dev/null && [[ -d $SRC/bar ]]; then
  BAR_BUILD=$(as_user mktemp -d)
  if as_user bash -c "cmake -S '$SRC/bar' -B '$BAR_BUILD' -DCMAKE_BUILD_TYPE=Release >'$BAR_BUILD/log' 2>&1 && cmake --build '$BAR_BUILD' -j\"\$(nproc)\" >>'$BAR_BUILD/log' 2>&1"; then
    install -D -m 755 "$BAR_BUILD/coolpilot-bar" "$DEST/libexec/coolpilot-bar"
    ok "built coolpilot-bar"
  else
    warn "could not build the status bar command (needs cmake, g++ and Qt 6 base); the Python one is used. Log: $BAR_BUILD/log"
    BAR_BUILD=""
  fi
  [[ -n ${BAR_BUILD:-} ]] && rm -rf "$BAR_BUILD"
else
  warn "cmake or g++ not found: the status bar command uses Python, which costs more CPU every few seconds"
fi

if $WANT_WINDOW && ((${#WINDOW_PKGS[@]})) && ! window_ok; then
  echo "==> Installing WebKitGTK for the CoolPilot window (${WINDOW_PKGS[*]})"
  PKG_LOG=$(mktemp)
  case "$DISTRO" in
    arch)   pacman -S --needed --noconfirm "${WINDOW_PKGS[@]}" ;;
    debian) export DEBIAN_FRONTEND=noninteractive
            apt-get install -y "${WINDOW_PKGS[@]}" || { apt-get update && apt-get install -y "${WINDOW_PKGS[@]}"; } ;;
    fedora) dnf install -y "${WINDOW_PKGS[@]}" ;;
    suse)   zypper -n install "${WINDOW_PKGS[@]}" ;;
    alpine) apk add "${WINDOW_PKGS[@]}" ;;
  esac >"$PKG_LOG" 2>&1 || true   # not fatal: the browser still works
  if window_ok; then ok "installed"; rm -f "$PKG_LOG"
  else warn "that didn't work, so CoolPilot will open in your browser. Try:  $(hint window)   (log: $PKG_LOG)"; fi
fi

echo "==> coolpilot command (/usr/local/bin/coolpilot)"
cat > /usr/local/bin/coolpilot <<'CLI'
#!/bin/sh
# CoolPilot from the terminal, scripts and status bars - see: coolpilot help
# `bar` runs every few seconds: use the small C++ program when it was built.
if [ "$1" = bar ] && [ -x /opt/coolpilot/libexec/coolpilot-bar ]; then exec /opt/coolpilot/libexec/coolpilot-bar; fi
PYTHONPATH=/opt/coolpilot/backend exec /opt/coolpilot/venv/bin/python -m coolpilot.cli "$@"
CLI
chmod 755 /usr/local/bin/coolpilot

echo "==> Config + token in /etc/coolpilot"
install -d -m 700 /etc/coolpilot
if [[ ! -s /etc/coolpilot/token ]]; then
  (umask 077; "$PYTHON" -c "import secrets; print(secrets.token_urlsafe(32))" > /etc/coolpilot/token)
fi

if [[ $INIT == systemd ]]; then
  echo "==> systemd services + udev rule"
  SYSTEMCTL=$(command -v systemctl)
  for u in coolpilot coolpilot-boot coolpilot-resume; do
    sed "s/@USER@/$USER_NAME/" "$SRC/systemd/$u.service" > "/etc/systemd/system/$u.service"
  done
  sed "s|/usr/bin/systemctl|$SYSTEMCTL|" "$SRC/systemd/90-coolpilot.rules" > /etc/udev/rules.d/90-coolpilot.rules
  udevadm control --reload 2>/dev/null || true   # no udev daemon in containers
  systemctl daemon-reload
  systemctl enable coolpilot-boot.service coolpilot-resume.service >/dev/null
  systemctl enable coolpilot.service >/dev/null
  systemctl restart coolpilot.service
else
  echo "==> OpenRC services + udev rule"
  RC_SERVICE=$(command -v rc-service)
  for u in coolpilot coolpilot-boot coolpilot-resume; do
    sed "s/@USER@/$USER_NAME/" "$SRC/openrc/$u" > "/etc/init.d/$u"
    chmod 755 "/etc/init.d/$u"
  done
  sed "s|@RC_SERVICE@|$RC_SERVICE|" "$SRC/openrc/90-coolpilot.rules" > /etc/udev/rules.d/90-coolpilot.rules
  udevadm control --reload 2>/dev/null || true   # no udev daemon in containers
  # elogind implements the same system-sleep hook directory as systemd-logind,
  # for re-applying the profile after resume (the udev rule above covers AC change)
  mkdir -p /usr/lib/elogind/system-sleep
  install -m 755 "$SRC/openrc/coolpilot-sleep" /usr/lib/elogind/system-sleep/coolpilot
  rc-update add coolpilot-boot default >/dev/null
  rc-update add coolpilot default >/dev/null
  rc-service coolpilot restart
fi

echo "==> Crash-test scripts in $USER_HOME/crashdiag (logs there are left alone)"
runuser -u "$USER_NAME" -- mkdir -p "$USER_HOME/crashdiag/logs"
install -m 755 -o "$USER_NAME" -g "$USER_GROUP" "$SRC/crashdiag/crashdiag.sh" "$USER_HOME/crashdiag/crashdiag.sh"
rm -f "$USER_HOME/crashdiag/pcie-watch.sh"   # removed in a later version

echo "==> App launcher entry + icon"
APPS="$USER_HOME/.local/share/applications"
ICONS="$USER_HOME/.local/share/icons/hicolor"
runuser -u "$USER_NAME" -- mkdir -p "$APPS" "$ICONS/256x256/apps" "$ICONS/scalable/apps"
install -m 644 -o "$USER_NAME" -g "$USER_GROUP" "$SRC/frontend/public/icon.png" "$ICONS/256x256/apps/coolpilot.png"
install -m 644 -o "$USER_NAME" -g "$USER_GROUP" "$SRC/frontend/public/icon.svg" "$ICONS/scalable/apps/coolpilot.svg"
runuser -u "$USER_NAME" -- gtk-update-icon-cache -q "$ICONS" 2>/dev/null || true
# Without its own window, don't add a second launcher if the user already made one (e.g. an Omarchy web app)
others=()
for f in "$APPS"/*.desktop; do [[ -e $f && $f != "$APPS/coolpilot.desktop" ]] && others+=("$f"); done
if ! window_ok && ((${#others[@]})) && grep -qs "127.0.0.1:$PORT\|localhost:$PORT" "${others[@]}"; then
  rm -f "$APPS/coolpilot.desktop"
  echo "   (you already have a launcher for http://127.0.0.1:$PORT - not adding another)"
else
  cat > "$APPS/coolpilot.desktop" <<DESKTOP
[Desktop Entry]
Name=CoolPilot
Comment=Fans, power, CPU frequency and crash diagnostics for your laptop
Exec=/usr/local/bin/coolpilot open
Icon=coolpilot
Terminal=false
Type=Application
Categories=System;Settings;
StartupNotify=true
StartupWMClass=coolpilot
DESKTOP
  chown "$USER_NAME:$USER_GROUP" "$APPS/coolpilot.desktop"
fi

up() { "$PYTHON" -c "import urllib.request as u; u.urlopen('http://127.0.0.1:$PORT/', timeout=2)" 2>/dev/null; }
for _ in $(seq 30); do up && break; sleep 0.5; done
if up; then
  grn "✅ CoolPilot is running. Open it from your app launcher, with the command 'coolpilot', or at http://127.0.0.1:$PORT"
elif [[ $INIT == systemd ]]; then
  red "⚠️  The service didn't answer yet. Check:  journalctl -u coolpilot -n 50"
else
  red "⚠️  The service didn't answer yet. Check:  tail -n 50 /var/log/coolpilot.log"
fi
