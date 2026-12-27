#include "displays/displaybackends.h"

#include "base/pyformat.h"
#include "base/tools.h"
#include "desktop/session.h"
#include "hardware/sysfs.h"

#include <QDir>
#include <QFileInfo>
#include <QHash>

#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace displays {

std::optional<tools::Output> run(const Desktop &s, const QStringList &cmd, int timeoutMs) {
    return session::runAsUser(s.uid, s.rundir, cmd, s.env, timeoutMs);
}

std::optional<QString> output(const Desktop &s, const QStringList &cmd) {
    const auto r = run(s, cmd);
    if (!r || r->exitCode != 0) return std::nullopt;
    return r->out;
}

void start(const Desktop &s, const QStringList &cmd) { session::startAsUser(s.uid, s.rundir, cmd, s.env); }

QString scaleText(double scale) {
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.6f", scale);
    return py::floatRepr(std::strtod(buf, nullptr));
}

QString fixed2(double v) {
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.2f", v);
    return QString::fromLatin1(buf);
}

namespace {

// The environment of the first of uid's programs called one of `names` (any program when empty) that has the variable
// `having`: that's where a session keeps its DISPLAY and XAUTHORITY. The fake /proc of the tests sits under
// COOLPILOT_SYSFS_ROOT.
std::optional<QHash<QString, QString>> processEnv(uint uid, const QStringList &names, const QString &having = {}) {
    const QString proc = sysfs::abs(QStringLiteral("proc"));
    QStringList pids;
    for (const QString &n : QDir(proc).entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        bool isNumber = false;
        n.toLongLong(&isNumber);
        if (isNumber) pids.append(n);
    }
    std::sort(pids.begin(), pids.end(),
              [](const QString &a, const QString &b) { return a.toLongLong() < b.toLongLong(); });
    for (const QString &pid : pids) {
        const QString dir = proc + QLatin1Char('/') + pid;
        if (QFileInfo(dir).ownerId() != uid) continue;
        if (!names.isEmpty() && !names.contains(session::processName(dir))) continue;
        const auto env = session::processEnvironment(dir);
        if (!env) continue;
        if (having.isEmpty() || !env->value(having).isEmpty()) return env;
    }
    return std::nullopt;
}

QStringList wayland(const QString &rundir) {
    const QString socket = session::waylandSocket(rundir);
    return socket.isEmpty() ? QStringList() : QStringList{QStringLiteral("WAYLAND_DISPLAY=") + socket};
}

QStringList picked(const QHash<QString, QString> &env, const QStringList &keys) {
    QStringList out;
    for (const QString &k : keys)
        if (!env.value(k).isEmpty()) out.append(k + QLatin1Char('=') + env.value(k));
    return out;
}

} // namespace

std::optional<Found> find() {
    for (const auto &s : session::sessions()) {
        const uint uid = s.first;
        const QString rundir = s.second;
        if (session::hyprSignature(rundir)) return Found{&hyprland, {uid, rundir, {}}};
        QFileInfoList socks = QDir(rundir).entryInfoList({QStringLiteral("sway-ipc.*.sock")},
                                                         QDir::AllEntries | QDir::System | QDir::NoDotAndDotDot);
        if (!socks.isEmpty()) {
            std::sort(socks.begin(), socks.end(),
                      [](const QFileInfo &a, const QFileInfo &b) { return a.lastModified() < b.lastModified(); });
            return Found{
                &sway,
                {uid, rundir,
                 QStringList{QStringLiteral("SWAYSOCK=") + socks.last().absoluteFilePath()} + wayland(rundir)}};
        }
        if (processEnv(uid, {QStringLiteral("gnome-shell"), QStringLiteral("mutter")}) &&
            tools::onPath(QStringLiteral("gdbus")))
            return Found{&gnome, {uid, rundir, {}}};
        if (const auto env = processEnv(
                uid, {QStringLiteral("plasmashell"), QStringLiteral("kwin_wayland"), QStringLiteral("kwin_x11")});
            env && tools::onPath(QStringLiteral("kscreen-doctor")))
            return Found{&kde,
                         {uid, rundir,
                          wayland(rundir) + picked(*env, {QStringLiteral("WAYLAND_DISPLAY"), QStringLiteral("DISPLAY"),
                                                          QStringLiteral("XAUTHORITY")})}};
        if (wayland(rundir).isEmpty() &&
            tools::onPath(QStringLiteral("xrandr"))) { // on Wayland, xrandr only sees a pretend X server
            if (const auto env = processEnv(uid, {}, QStringLiteral("DISPLAY")))
                return Found{&x11,
                             {uid, rundir, picked(*env, {QStringLiteral("DISPLAY"), QStringLiteral("XAUTHORITY")})}};
        }
    }
    return std::nullopt;
}

} // namespace displays
