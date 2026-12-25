#!/usr/bin/env bash
# Builds and tests the C++ helpers on Arch Linux: the "Wipe files" helper (wipe/) and the status bar command (bar/). Run as root inside
# an archlinux container started with --privileged (the free-space tests use an
# unprivileged user namespace, which the default container profile blocks; --tmpfs /tmp:exec
# because the tests expect the plain filesystem a desktop has, not an overlay):
#   docker run --rm --privileged --tmpfs /tmp:exec -v "$PWD:/src:ro" archlinux:latest bash /src/ci/wipe-test.sh
# The helper refuses to run as root, so everything after the packages runs as a user.
# The helpers are optional in CoolPilot and the other distros don't build it.
set -euo pipefail

pacman -Syu --noconfirm --needed base-devel cmake qt6-base python python-flask python-waitress python-pytest util-linux >/dev/null
id tester >/dev/null 2>&1 || useradd -m tester
# The source is mounted read-only: work in a copy the user owns.
work=$(mktemp -d)
cp -R /src/. "$work/"
rm -rf "$work/wipe/build" "$work/bar/build"
chown -R tester "$work"

su tester -c "
  set -euo pipefail
  cd '$work'
  cmake -S wipe -B wipe/build -DCMAKE_BUILD_TYPE=Release
  cmake --build wipe/build -j\$(nproc)
  (cd wipe/build && ctest --output-on-failure)
  # The page's backend tests that run the real helper, in temporary folders.
  (cd backend && python -m pytest -q tests/test_wipe_files.py)
  # The status bar command must print what the Python one prints, on fixed answers from a fake service.
  cmake -S bar -B bar/build -DCMAKE_BUILD_TYPE=Release
  cmake --build bar/build -j\$(nproc)
  python bar/tests/compare.py bar/build/coolpilot-bar
"
