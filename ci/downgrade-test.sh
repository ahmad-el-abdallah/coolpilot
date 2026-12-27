#!/usr/bin/env bash
# Going back: install the new version, use it, install the last Python version (git tag python-last) over it, and check that the
# settings, the token and the history are still there and the Python service reads them. Then update again.
# Runs inside the OpenRC test container (ci/Dockerfile.openrc plus python3 and pip), with /src the new tree and /old the tag:
#   git worktree add /tmp/old python-last
#   docker run -d --name cp --init --privileged -v /sys:/sys:ro -v "$PWD:/src:ro" -v /tmp/old:/old:ro coolpilot-test-openrc
#   docker exec cp bash /src/ci/downgrade-test.sh
# A container shares the machine's /sys: mount it read-only (-v /sys:/sys:ro) so nothing reaches the hardware.
set -euo pipefail
step() { printf '\n==== %s\n' "$*"; }
grep -q ' /sys sysfs ro' /proc/mounts || [[ ${COOLPILOT_TEST_VM:-} == 1 ]] || { echo "/sys is writable: start the container with -v /sys:/sys:ro, or set COOLPILOT_TEST_VM=1 in a throwaway VM"; exit 1; }
apk add --no-cache python3 py3-pip >/dev/null
rc-status >/dev/null
# the Python version's OpenRC script says "need net"; a container may have no networking to give it (rootless podman)
cat > /etc/init.d/fakenet <<'RC'
#!/sbin/openrc-run
depend() { provide net; }
start() { return 0; }
RC
chmod 755 /etc/init.d/fakenet

step "install the new version and use it"
cd /src && SUDO_USER=tester ./install.sh >/dev/null
runuser -u tester -- coolpilot alerts off
runuser -u tester -- coolpilot export /tmp/before.json
sleep 6   # the black box records every 2 s
before_rows=$(sqlite3 /var/lib/coolpilot/blackbox.db "SELECT COUNT(*) FROM samples")
echo "history before: $before_rows"
cp /etc/coolpilot/config.json /tmp/config.before
cp /etc/coolpilot/token /tmp/token.before

step "go back to the Python version"
cd /old && SUDO_USER=tester ./install.sh --no-window >/tmp/old-install.log 2>&1 || { tail -30 /tmp/old-install.log; exit 1; }
rc-service coolpilot status | grep -q started
# the Python installer doesn't know the C++ programs: they stay in /opt/coolpilot/libexec, unused, but must not run
if pgrep -x coolpilotd >/dev/null; then echo "the C++ service still runs next to the Python one"; pgrep -ax coolpilotd; exit 1; fi
[[ ! -S /run/coolpilot/socket ]] || { echo "the C++ socket is still there"; exit 1; }
for _ in $(seq 20); do (exec 3<>/dev/tcp/127.0.0.1/8787) 2>/dev/null && break; sleep 0.5; done
(exec 3<>/dev/tcp/127.0.0.1/8787) 2>/dev/null || { echo "the Python service doesn't answer"; tail -20 /var/log/coolpilot.log; exit 1; }

step "settings, token and history are still there"
cmp /etc/coolpilot/token /tmp/token.before
cmp /etc/coolpilot/config.json /tmp/config.before
coolpilot status
coolpilot alerts | grep -qi 'off'
after_rows=$(sqlite3 /var/lib/coolpilot/blackbox.db "SELECT COUNT(*) FROM samples")
echo "history after: $after_rows"
((before_rows > 0 && after_rows >= before_rows)) || { echo "history was lost"; exit 1; }

step "update to the new version again"
cd /src && SUDO_USER=tester ./install.sh >/dev/null
runuser -u tester -- coolpilot status >/dev/null
cmp /etc/coolpilot/token /tmp/token.before
[[ ! -e /opt/coolpilot/venv ]]
echo OK
