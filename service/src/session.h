#pragma once
// The user's desktop, as far as the service needs to find it. (Talking to it, the night light itself, displays: phase 2e.)
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QPair>
#include <QString>
#include <functional>
#include <optional>

namespace session {

void setRunUser(const QString &dir);
// (user id, runtime dir) of every logged-in user with a session bus; as root every real user, otherwise only whoever runs this
QList<QPair<uint, QString>> sessions();
// (user id, runtime dir) of the first logged-in user running Hyprland
std::optional<QPair<uint, QString>> findHyprland();
// The home folder of a session user (COOLPILOT_SESSION_HOME replaces it, for tests); empty when there is none
QString home(uint uid);
// The Hyprland instance name in `rundir`, if there is one, preferring one still running: hyprctl can't find the instance without it
std::optional<QString> hyprSignature(const QString &rundir);
// The first compositor socket in `rundir`, as WAYLAND_DISPLAY wants it ("wayland-1"); empty when there is none
QString waylandSocket(const QString &rundir);
// The name of the program in a folder of /proc (empty when it can't be read), and its environment
QString processName(const QString &procDir);
std::optional<QHash<QString, QString>> processEnvironment(const QString &procDir);

struct Run {
    int exitCode = -1;
    QString out;
    QString err;   // what the program wrote to its error output
};
// Runs `cmd` (program and arguments, no shell) inside uid's session: its runtime dir and D-Bus bus, `extraEnv` ("NAME=value") added, with
// the user's own rights when this runs as root (no extra groups). None when it can't start or takes longer than the timeout (killed then).
// The same, but the program is left running by itself (nothing to wait for or read); false when it can't be started
bool startAsUser(uint uid, const QString &rundir, const QStringList &cmd, const QStringList &extraEnv = {});
std::optional<Run> runAsUser(uint uid, const QString &rundir, const QStringList &cmd, const QStringList &extraEnv = {}, int timeoutMs = 5000);
// The same without waiting: `done(true)` when it ended with 0, `done(false)` when it failed, could not start or ran past the timeout (killed then)
void runAsUserAsync(uint uid, const QString &rundir, const QStringList &cmd, int timeoutMs, std::function<void(bool ok)> done);
// hyprctl inside the user's Hyprland session; None when there is no Hyprland instance in `rundir` or hyprctl can't run
std::optional<Run> hyprctl(uint uid, const QString &rundir, const QStringList &args);

}  // namespace session

namespace workspaces {
// The ten fixed slots with their windows; {"available": false, "workspaces": []} without a Hyprland session
QJsonObject describe();
QJsonObject switchTo(qint64 workspace);                                       // throws Failure
QJsonObject move(const QString &address, qint64 workspace, bool follow);      // throws Failure
}  // namespace workspaces

namespace nightLight {
// A saved night light setup (from a backup) checked and filled in, or Failure
QJsonObject checkSaved(const QJsonValue &saved);
// Save it, and switch to it when there is a desktop to switch
QJsonObject restore(const QJsonObject &cfg);
QJsonObject describe();
// Switch to `mode` with the values of `over` that are set (a null counts as not set); throws Failure
QJsonObject setMode(const QString &mode, const QJsonObject &over, bool save = true);
// At boot and after sleep: put the saved setup back (nothing when it is off)
QJsonObject enforce();
}  // namespace nightLight

namespace alerts {
QJsonObject state();
QJsonObject normalize(const QJsonObject &body);   // throws Failure
QJsonObject update(const QJsonObject &body);      // throws Failure
void clearRecent();
bool isKind(const QString &kind);
bool isOn(const QString &kind);                      // this alert and alerts as a whole are switched on
void watchReading(const QJsonObject &reading);       // one black box reading: raises what it means (CPU hot, battery, Stability off)
QJsonObject test();                                  // show a test alert on every desktop: {sent, via, error?}
void crashHappened(const QJsonObject &event);        // at start: the newest crash event, alerted about once
}  // namespace alerts

namespace device {
QString name();      // "ASUS TUF Gaming A15 FA507NVR"
QString cpuModel();
}  // namespace device

namespace pointer {
QJsonObject describe();
QJsonObject set(const QString &kind, double value);   // throws Failure
QJsonObject inputLua();
QJsonObject setInputLua(const QJsonValue &content);   // throws Failure
}  // namespace pointer
