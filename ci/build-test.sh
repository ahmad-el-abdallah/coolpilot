#!/usr/bin/env bash
# Builds and tests the C++ programs on Arch Linux: the helpers that wipe (wipe/) and recover files (recover/), the status bar
# command (bar/), the `coolpilot` command (cli/), the Qt Quick window (window/) and the service (service/). Run as root inside
# an archlinux container started with --privileged (the free-space tests use an
# unprivileged user namespace, which the default container profile blocks, and the recovery tests use FUSE; --tmpfs /tmp:exec
# because the tests expect the plain filesystem a desktop has, not an overlay):
#   docker run --rm --privileged --tmpfs /tmp:exec -v "$PWD:/src:ro" archlinux:latest bash /src/ci/build-test.sh
# The helper refuses to run as root, so everything after the packages runs as a user.
# SANITIZE=1 (the "sanitizers" job): every program is built in Debug with the address and undefined-behaviour checkers on
# (service and cli always are), and all the tests run against those builds. A memory mistake or undefined behaviour then
# fails here, and not on a laptop. Leak reports are off: Qt keeps objects until exit on purpose.
# The helpers are optional in CoolPilot and the other distros don't build it.
set -euo pipefail

pacman -Syu --noconfirm --needed base-devel cmake qt6-base qt6-declarative qt6-svg python python-pytest util-linux \
  sleuthkit fuse3 testdisk ddrescue dbus >/dev/null
if [ "${SANITIZE:-}" = 1 ]; then
  rel="-DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_FLAGS='-fsanitize=address,undefined -fno-omit-frame-pointer'"
  san_env="export ASAN_OPTIONS=detect_leaks=0:exitcode=86 UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1:exitcode=86"
else
  rel="-DCMAKE_BUILD_TYPE=Release"
  san_env=":"
fi
id tester >/dev/null 2>&1 || useradd -m tester
# The source is mounted read-only: work in a copy the user owns.
work=$(mktemp -d)
cp -R /src/. "$work/"
rm -rf "$work/wipe/build" "$work/recover/build" "$work/bar/build" "$work/cli/build" "$work/window/build" "$work/service/build"
chown -R tester "$work"

su tester -c "
  set -euo pipefail
  $san_env
  cd '$work'
  cmake -S wipe -B wipe/build $rel
  cmake --build wipe/build -j\$(nproc)
  (cd wipe/build && ctest --output-on-failure)
  cmake -S recover -B recover/build $rel
  cmake --build recover/build -j\$(nproc)
  (cd recover/build && ctest --output-on-failure)
  # The status bar command (AF_UNIX, no event loop) is built in Release and checked below against both fake answers and coolpilotd.
  cmake -S bar -B bar/build $rel
  cmake --build bar/build -j\$(nproc)
  # The coolpilot command on the service socket, checked by the contract tests below; built with the checkers on too.
  cmake -S cli -B cli/build -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_FLAGS='-fsanitize=address,undefined -fno-omit-frame-pointer'
  cmake --build cli/build -j\$(nproc)
  # The window draws offscreen against a fake service, and prints no QML warning.
  cmake -S window -B window/build $rel
  cmake --build window/build -j\$(nproc)
  python window/tests/smoke.py window/build/coolpilot-window
  # The sliders and the fan curve take mouse and keyboard input (QtQuickTest, no desktop).
  QMLTESTRUNNER=/usr/lib/qt6/bin/qmltestrunner window/tests/run-qml.sh
  # The C++ service must pass the contract tests on its socket (tests/contract, which also run the real wipe and recovery helpers in temporary folders),
  # built with the address and undefined-behaviour checkers on, so a memory mistake fails here and not on a laptop.
  cmake -S service -B service/build -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_FLAGS='-fsanitize=address,undefined -fno-omit-frame-pointer'
  cmake --build service/build -j\$(nproc)
  (cd service/build && ctest --output-on-failure)
  # The status bar command must print the expected JSON on fixed answers, and answer against the real coolpilotd.
  python bar/tests/compare.py bar/build/coolpilot-bar service/build/coolpilotd
  # The window against the real service on the fake machine (every page draws, no QML warning, no sanitizer report).
  python window/tests/e2e.py window/build/coolpilot-window service/build/coolpilotd
  (cd tests && ASAN_OPTIONS=detect_leaks=0:exitcode=86 UBSAN_OPTIONS=halt_on_error=1:exitcode=86 COOLPILOT_CONTRACT_CLI_CMD='$work/cli/build/coolpilot-cli' COOLPILOT_CONTRACT_TOOLS_CMD='$work/window/build/coolpilot-tools' COOLPILOT_CONTRACT_CMD='$work/service/build/coolpilotd' COOLPILOT_CONTRACT_APPLY_CMD='$work/service/build/coolpilotd --apply' python -m pytest -q)
"
