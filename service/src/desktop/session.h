#pragma once
// The logged-in users' desktop sessions: finding them, and running the desktop's own programs in them as that user.
#include "base/tools.h"

#include <QHash>
#include <QList>
#include <QPair>
#include <QString>

#include <functional>
#include <optional>

namespace session {

void setRunUser(const QString &dir);
// (user id, runtime dir) of every logged-in user with a session bus; as root every real user, otherwise only whoever
// runs this
QList<QPair<uint, QString>> sessions();
// (user id, runtime dir) of the first logged-in user running Hyprland
std::optional<QPair<uint, QString>> findHyprland();
// The home folder of a session user (COOLPILOT_SESSION_HOME replaces it, for tests); empty when there is none
QString home(uint uid);
// The Hyprland instance name in `rundir`, if there is one, preferring one still running: hyprctl can't find the
// instance without it
std::optional<QString> hyprSignature(const QString &rundir);
// The first compositor socket in `rundir`, as WAYLAND_DISPLAY wants it ("wayland-1"); empty when there is none
QString waylandSocket(const QString &rundir);
// The name of the program in a folder of /proc (empty when it can't be read), and its environment
QString processName(const QString &procDir);
std::optional<QHash<QString, QString>> processEnvironment(const QString &procDir);

// Runs `cmd` (program and arguments, no shell) inside uid's session: its runtime dir and D-Bus bus, `extraEnv`
// ("NAME=value") added, with the user's own rights when this runs as root (no extra groups). None when it can't start
// or takes longer than the timeout (killed then).
std::optional<tools::Output> runAsUser(uint uid, const QString &rundir, const QStringList &cmd,
                                       const QStringList &extraEnv = {}, int timeoutMs = 5000);
// The same, but the program is left running by itself (nothing to wait for or read); false when it can't be started
bool startAsUser(uint uid, const QString &rundir, const QStringList &cmd, const QStringList &extraEnv = {});
// The same without waiting: `done(true)` when it ended with 0, `done(false)` when it failed, could not start or ran
// past the timeout (killed then)
void runAsUserAsync(uint uid, const QString &rundir, const QStringList &cmd, int timeoutMs,
                    std::function<void(bool ok)> done);
// hyprctl inside the user's Hyprland session; None when there is no Hyprland instance in `rundir` or hyprctl can't run
std::optional<tools::Output> hyprctl(uint uid, const QString &rundir, const QStringList &args);

} // namespace session
