#!/usr/bin/env bash
# Install / update CoolPilot.
#
#   sudo ./install.sh              install or update
#   ./install.sh --check           only check this system (no changes, no root needed)
#   sudo ./install.sh --no-window  service, `coolpilot` command and status bar only (no Qt Quick window)
#
# Builds the C++ programs (service, window, command, status bar, wipe and recovery helpers) from this folder with CMake and Qt 6,
# and installs them to /opt/coolpilot/libexec. Nothing is touched until every program has built, so a failed build
# leaves the old install running.
#
# Works on any systemd distro (Arch, Debian/Ubuntu, Fedora, openSUSE, ...) and
# any OpenRC distro (Alpine, Gentoo, Artix, Devuan, ...).
set -euo pipefail

SRC=$(cd "$(dirname "$0")" && pwd)
DEST=/opt/coolpilot
BIN=$DEST/libexec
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
# What building needs (CMake, a C++ compiler, Qt 6.4+ base) and what the window needs on top
# (Qt Quick, Qt Svg, and the Wayland plugin; Debian and Ubuntu ship Qt's QML modules as separate packages).
case "$DISTRO" in
  arch)   BUILD_PKGS=(cmake gcc make qt6-base)
          WINDOW_PKGS=(qt6-declarative qt6-svg qt6-wayland)
          RECOVER_PKGS=(sleuthkit fuse3 zlib pkgconf testdisk ddrescue) ;;
  debian) BUILD_PKGS=(cmake g++ make qt6-base-dev)
          WINDOW_PKGS=(qt6-declarative-dev qt6-svg-dev qt6-wayland qml6-module-qtqml qml6-module-qtqml-workerscript
                       qml6-module-qtquick qml6-module-qtquick-controls qml6-module-qtquick-layouts
                       qml6-module-qtquick-shapes qml6-module-qtquick-templates qml6-module-qtquick-window)
          RECOVER_PKGS=(libtsk-dev libfuse3-dev fuse3 zlib1g-dev pkg-config testdisk gddrescue) ;;
  fedora) BUILD_PKGS=(cmake gcc-c++ make qt6-qtbase-devel)
          WINDOW_PKGS=(qt6-qtdeclarative-devel qt6-qtsvg-devel qt6-qtwayland)
          RECOVER_PKGS=(sleuthkit-devel fuse3-devel fuse3 zlib-devel pkgconf-pkg-config testdisk ddrescue) ;;
  suse)   BUILD_PKGS=(cmake gcc-c++ make qt6-base-devel)
          WINDOW_PKGS=(qt6-declarative-devel qt6-svg-devel qt6-wayland)
          # not zlib-devel by name: Qt's packages bring zlib-ng's, and the two conflict
          RECOVER_PKGS=(sleuthkit-devel fuse3-devel fuse3 'pkgconfig(zlib)' pkgconf-pkg-config photorec gnu_ddrescue) ;;
  alpine) BUILD_PKGS=(cmake g++ make qt6-qtbase-dev)
          WINDOW_PKGS=(qt6-qtdeclarative-dev qt6-qtsvg-dev qt6-qtwayland)
          RECOVER_PKGS=(sleuthkit-dev fuse3-dev fuse3 zlib-dev pkgconf testdisk ddrescue) ;;
  *)      BUILD_PKGS=(); WINDOW_PKGS=(); RECOVER_PKGS=() ;;   # Gentoo and the rest: only a hint
esac
$WANT_WINDOW || WINDOW_PKGS=()
hint() {  # the distro's command that installs them
  case "$DISTRO" in
    arch)   echo "sudo pacman -S --needed ${BUILD_PKGS[*]} ${WINDOW_PKGS[*]}" ;;
    debian) echo "sudo apt install ${BUILD_PKGS[*]} ${WINDOW_PKGS[*]}" ;;
    fedora) echo "sudo dnf install ${BUILD_PKGS[*]} ${WINDOW_PKGS[*]}" ;;
    suse)   echo "sudo zypper install ${BUILD_PKGS[*]} ${WINDOW_PKGS[*]}" ;;
    alpine) echo "sudo apk add ${BUILD_PKGS[*]} ${WINDOW_PKGS[*]}" ;;
    gentoo) echo "sudo emerge dev-build/cmake dev-qt/qtbase dev-qt/qtdeclarative dev-qt/qtsvg dev-qt/qtwayland" ;;
    *)      echo "install CMake, a C++ compiler and Qt 6.4+ (base, declarative, svg, wayland) with your package manager" ;;
  esac
}

# Is a CMake package (Qt6Core, Qt6Quick, ...) installed? Looks where distros put them.
have_cmake_pkg() {
  local d
  for d in /usr/lib /usr/lib64 /usr/lib/*-linux-gnu /usr/lib/*-linux-musl /usr/local/lib /usr/local/lib64 /usr/share; do
    [[ -e $d/cmake/$1/$1Config.cmake ]] && return 0
  done
  return 1
}
# The Qt version (6.4 is what Debian 12 and Ubuntu 24.04 ship)
qt_version() {
  local d f
  for d in /usr/lib /usr/lib64 /usr/lib/*-linux-gnu /usr/lib/*-linux-musl /usr/local/lib /usr/local/lib64; do
    f=$d/cmake/Qt6/Qt6ConfigVersionImpl.cmake
    [[ -e $f ]] || f=$d/cmake/Qt6/Qt6ConfigVersion.cmake
    [[ -e $f ]] && sed -n 's/^set(PACKAGE_VERSION "\([0-9.]*\)").*/\1/p' "$f" | head -1 && return
  done
}
build_deps_ok() {
  command -v cmake >/dev/null && command -v g++ >/dev/null || return 1
  command -v make >/dev/null || command -v ninja >/dev/null || return 1
  have_cmake_pkg Qt6Core && have_cmake_pkg Qt6Network && have_cmake_pkg Qt6DBus || return 1
  if $WANT_WINDOW; then
    have_cmake_pkg Qt6Quick && have_cmake_pkg Qt6QuickControls2 && have_cmake_pkg Qt6Svg || return 1
  fi
}
# What recovering deleted files needs: The Sleuth Kit's library, libfuse 3 and zlib to build, PhotoRec and ddrescue to run
recover_deps_ok() {
  $WANT_WINDOW || return 0
  command -v pkg-config >/dev/null && pkg-config --exists fuse3 zlib && [[ -e /usr/include/tsk/libtsk.h ]] || return 1
  PATH=$PATH:/usr/sbin:/sbin command -v photorec >/dev/null && command -v ddrescue >/dev/null
}
install_packages() {
  case "$DISTRO" in
    arch)   pacman -S --needed --noconfirm "$@" ;;
    debian) export DEBIAN_FRONTEND=noninteractive
            apt-get install -y "$@" || { apt-get update && apt-get install -y "$@"; } ;;
    fedora) dnf install -y "$@" ;;
    suse)   zypper -n install "$@" ;;
    alpine) apk add "$@" ;;
    *)      return 1 ;;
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
  bad "systemd or OpenRC is required (services for CoolPilot and boot re-apply)"; FATAL=1
fi

# ------------------------------------------------------------------ what building needs
if build_deps_ok; then
  ok "CMake, C++ compiler and Qt 6 ($(qt_version || echo '?'))"
elif ((${#BUILD_PKGS[@]})); then
  if $CHECK_ONLY; then warn "build tools or Qt 6 are missing: the installer adds them (${BUILD_PKGS[*]} ${WINDOW_PKGS[*]})"
  else warn "build tools or Qt 6 are missing: installing them (${BUILD_PKGS[*]} ${WINDOW_PKGS[*]})"; fi
else
  bad "CMake, a C++ compiler and Qt 6.4+ are needed to build CoolPilot  →  $(hint)"; FATAL=1
fi
if [[ -z $(find "$SRC/service/src" -name main.cpp 2>/dev/null) ]]; then bad "service/src is missing: run this from the CoolPilot folder"; FATAL=1; fi

# ------------------------------------------------------------------ the laptop
if [[ -e /sys/firmware/acpi/platform_profile ]]; then ok "performance modes (platform_profile)"; else warn "no platform_profile — performance mode switching unavailable"; fi
if [[ -d /sys/class/firmware-attributes/asus-armoury ]]; then ok "ASUS power limits (asus-armoury)"
else warn "no asus-armoury driver — CPU/GPU power limits will show as not supported (needs a newer kernel)"; fi
if grep -qx asus_custom_fan_curve /sys/class/hwmon/hwmon*/name 2>/dev/null; then ok "custom fan curves"; else warn "no ASUS custom fan curves on this kernel/model"; fi
if [[ ! -d /sys/devices/platform/asus-nb-wmi ]]; then warn "asus-nb-wmi not loaded — is this an ASUS laptop?"; fi

# ------------------------------------------------------------------ optional
if recover_deps_ok; then $WANT_WINDOW && ok "recovering deleted files (The Sleuth Kit, FUSE, PhotoRec, ddrescue)"
elif ((${#RECOVER_PKGS[@]})); then warn "for recovering deleted files the installer adds: ${RECOVER_PKGS[*]}"
else warn "recovering deleted files needs The Sleuth Kit, FUSE 3, zlib, PhotoRec (testdisk) and GNU ddrescue"; fi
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
if ((FATAL)); then red "==> Can't install until the ✗ items above are fixed."; exit 1; fi
if $CHECK_ONLY; then grn "==> This system can run CoolPilot. Install with:  sudo ./install.sh"; exit 0; fi

# ================================================================== install
as_user() { runuser -u "$USER_NAME" -- "$@"; }

if ! build_deps_ok; then
  echo "==> Installing build tools and Qt 6 (${BUILD_PKGS[*]} ${WINDOW_PKGS[*]})"
  PKG_LOG=$(mktemp)
  install_packages "${BUILD_PKGS[@]}" "${WINDOW_PKGS[@]}" >"$PKG_LOG" 2>&1 || true
  if build_deps_ok; then ok "installed"; rm -f "$PKG_LOG"
  else red "that didn't work. Install them yourself:  $(hint)   (log: $PKG_LOG)"; exit 1; fi
fi
QT=$(qt_version || true)
if [[ -n $QT ]] && [[ $(printf '%s\n6.4\n' "$QT" | sort -V | head -1) != 6.4 ]]; then
  red "Qt $QT is too old: CoolPilot needs Qt 6.4 or newer"; exit 1
fi

if ! recover_deps_ok && ((${#RECOVER_PKGS[@]})); then
  echo "==> Installing what recovering deleted files needs (${RECOVER_PKGS[*]})"
  PKG_LOG=$(mktemp)
  if install_packages "${RECOVER_PKGS[@]}" >"$PKG_LOG" 2>&1 && recover_deps_ok; then ok "installed"; rm -f "$PKG_LOG"
  else warn "that didn't work, so recovering deleted files may stay off (log: $PKG_LOG)"; fi
fi

# ------------------------------------------------------------------ build everything first
# Nothing on the system is touched until all of it has built: a failed build leaves the old install running.
BUILD_ROOT=$(as_user mktemp -d)   # the user builds, so the folder is theirs
trap 'rm -rf "$BUILD_ROOT"' EXIT
build() {  # build <folder> <target> <output file> <required|optional>
  local dir=$1 target=$2 out=$3 need=$4 b="$BUILD_ROOT/$1"
  echo "==> Building $out"
  if as_user bash -c "mkdir -p '$b' && cmake -S '$SRC/$dir' -B '$b' -DCMAKE_BUILD_TYPE=Release >'$b/log' 2>&1 && cmake --build '$b' --target '$target' -j\"\$(nproc)\" >>'$b/log' 2>&1"; then
    ok "built $out"
  elif [[ $need == required ]]; then
    tail -n 30 "$b/log" || true
    red "building $out failed (the last lines of the log are above). Nothing was changed: the installed version still runs."
    exit 1
  else
    tail -n 5 "$b/log" || true
    warn "could not build $out; it stays off (the Wipe & recover page then says so)"
    return 1
  fi
}
build service coolpilotd coolpilotd required
build cli coolpilot-cli coolpilot-cli required
build bar coolpilot-bar coolpilot-bar required
HAVE_WINDOW=false
if $WANT_WINDOW; then build window coolpilot-window coolpilot-window required && HAVE_WINDOW=true; fi
HAVE_WIPE=false
build wipe coolpilot-wipe coolpilot-wipe optional && HAVE_WIPE=true || true
HAVE_RECOVER=false
if $WANT_WINDOW; then build recover coolpilot-recover coolpilot-recover optional && HAVE_RECOVER=true || true; fi

# ------------------------------------------------------------------ stop the old service (with its own scripts), migrate old names
# Two services must never write to the hardware: the old one stops before anything is replaced.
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
  [[ $INIT == systemd ]] && systemctl daemon-reload
fi
echo "==> Stopping the running service"
if [[ $INIT == systemd ]]; then
  systemctl stop coolpilot.service 2>/dev/null || true
else
  rc-service coolpilot stop 2>/dev/null || true
fi

echo "==> Installing the programs to $BIN"
# What the Python version left behind
rm -rf "$DEST/backend" "$DEST/frontend" "$DEST/venv"
rm -rf "$BIN"
install -d -m 755 "$BIN"
install -m 755 "$BUILD_ROOT/service/coolpilotd" "$BIN/coolpilotd"
install -m 755 "$BUILD_ROOT/cli/coolpilot-cli" "$BIN/coolpilot-cli"
install -m 755 "$BUILD_ROOT/bar/coolpilot-bar" "$BIN/coolpilot-bar"
$HAVE_WINDOW && install -m 755 "$BUILD_ROOT/window/coolpilot-window" "$BIN/coolpilot-window"
$HAVE_WIPE && install -m 755 "$BUILD_ROOT/wipe/coolpilot-wipe" "$BIN/coolpilot-wipe"
$HAVE_RECOVER && install -m 755 "$BUILD_ROOT/recover/coolpilot-recover" "$BIN/coolpilot-recover"
command -v restorecon >/dev/null && restorecon -R "$DEST" 2>/dev/null || true   # SELinux (Fedora)

echo "==> coolpilot command (/usr/local/bin/coolpilot)"
cat > /usr/local/bin/coolpilot <<'CLI'
#!/bin/sh
# CoolPilot from the terminal, scripts and status bars - see: coolpilot help
# `bar` runs every few seconds: the small program that has no event loop.
if [ "$1" = bar ]; then exec /opt/coolpilot/libexec/coolpilot-bar; fi
exec /opt/coolpilot/libexec/coolpilot-cli "$@"
CLI
chmod 755 /usr/local/bin/coolpilot

echo "==> Config + token in /etc/coolpilot"
install -d -m 700 /etc/coolpilot
if [[ ! -s /etc/coolpilot/token ]]; then
  # not used by this version (the socket checks who is calling); kept so going back to the Python version works
  (umask 077; head -c 32 /dev/urandom | base64 | tr '+/' '-_' | tr -d '=\n' > /etc/coolpilot/token)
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
  rc-service coolpilot start
fi

# The crash-test scripts older versions installed. Their logs stay: only empty folders go.
as_user rm -f "$USER_HOME/crashdiag/crashdiag.sh" "$USER_HOME/crashdiag/pcie-watch.sh"
as_user rmdir "$USER_HOME/crashdiag/logs" "$USER_HOME/crashdiag" 2>/dev/null || true

echo "==> App launcher entry + icon"
APPS="$USER_HOME/.local/share/applications"
ICONS="$USER_HOME/.local/share/icons/hicolor"
as_user mkdir -p "$APPS" "$ICONS/256x256/apps" "$ICONS/scalable/apps"
install -m 644 -o "$USER_NAME" -g "$USER_GROUP" "$SRC/window/icons/coolpilot.png" "$ICONS/256x256/apps/coolpilot.png"
install -m 644 -o "$USER_NAME" -g "$USER_GROUP" "$SRC/window/src/coolpilot.svg" "$ICONS/scalable/apps/coolpilot.svg"
as_user gtk-update-icon-cache -q "$ICONS" 2>/dev/null || true
if $HAVE_WINDOW; then
  cat > "$APPS/coolpilot.desktop" <<DESKTOP
[Desktop Entry]
Name=CoolPilot
Comment=Fans, power, CPU frequency and displays for your laptop
Exec=/usr/local/bin/coolpilot open
Icon=coolpilot
Terminal=false
Type=Application
Categories=System;Settings;
StartupNotify=true
StartupWMClass=coolpilot
DESKTOP
  chown "$USER_NAME:$USER_GROUP" "$APPS/coolpilot.desktop"
else
  rm -f "$APPS/coolpilot.desktop"
fi
# an old launcher that opened the web page (http://127.0.0.1:8787) no longer works: there is no web page now
for f in "$APPS"/*.desktop; do
  [[ -e $f && $f != "$APPS/coolpilot.desktop" ]] || continue
  if grep -qs '127.0.0.1:8787\|localhost:8787' "$f"; then
    warn "$f opens http://127.0.0.1:8787, which doesn't exist any more (CoolPilot has its own window): delete it"
  fi
done

# the service answers only the user it was installed for, so the check runs as that user
up() { as_user /usr/local/bin/coolpilot status >/dev/null 2>&1; }
for _ in $(seq 30); do up && break; sleep 0.5; done
if up; then
  grn "✅ CoolPilot is running. Open it from your app launcher, or with the command 'coolpilot'. There is no web page any more (http://127.0.0.1:8787 is gone)."
elif [[ $INIT == systemd ]]; then
  red "⚠️  The service didn't answer yet. Check:  journalctl -u coolpilot -n 50"
else
  red "⚠️  The service didn't answer yet. Check:  tail -n 50 /var/log/coolpilot.log"
fi
