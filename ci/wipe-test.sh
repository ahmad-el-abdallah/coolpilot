#!/usr/bin/env bash
# Builds and tests the "Wipe files" helper (wipe/) on Arch Linux. Run as root inside
# an archlinux container started with --privileged (the free-space tests use an
# unprivileged user namespace, which the default container profile blocks; --tmpfs /tmp:exec
# because the tests expect the plain filesystem a desktop has, not an overlay):
#   docker run --rm --privileged --tmpfs /tmp:exec -v "$PWD:/src:ro" archlinux:latest bash /src/ci/wipe-test.sh
# The helper refuses to run as root, so everything after the packages runs as a user.
# The helper is optional in CoolPilot and the other distros don't build it.
set -euo pipefail

pacman -Syu --noconfirm --needed base-devel cmake qt6-base python python-flask python-waitress python-pytest util-linux >/dev/null
id tester >/dev/null 2>&1 || useradd -m tester
# The source is mounted read-only: work in a copy the user owns.
work=$(mktemp -d)
cp -R /src/. "$work/"
rm -rf "$work/wipe/build"
chown -R tester "$work"

su tester -c "
  set -euo pipefail
  cd '$work'
  cmake -S wipe -B wipe/build -DCMAKE_BUILD_TYPE=Release
  cmake --build wipe/build -j\$(nproc)
  (cd wipe/build && ctest --output-on-failure)
  # The page's backend tests that run the real helper, in temporary folders.
  cd backend && python -m pytest -q tests/test_wipe_files.py
"
