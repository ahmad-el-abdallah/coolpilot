#include "displaybackends.h"

#include "pyformat.h"
#include "session.h"
#include "sysfs.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QStandardPaths>
#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace displays {

std::optional<session::Run> run(const Desktop &s, const QStringList &cmd, int timeoutMs) { return session::runAsUser(s.uid, s.rundir, cmd, s.env, timeoutMs); }

std::optional<QString> output(const Desktop &s, const QStringList &cmd) {
    const auto r = run(s, cmd);
    if (!r || r->exitCode != 0) return std::nullopt;
    return r->out;
}

void start(const Desktop &s, const QStringList &cmd) { session::startAsUser(s.uid, s.rundir, cmd, s.env); }

bool onPath(const QString &program) { return !QStandardPaths::findExecutable(program).isEmpty(); }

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

// The environment of the first of uid's programs called one of `names` (any program when empty) that has the variable `having`: that's where a
// session keeps its DISPLAY and XAUTHORITY. The fake /proc of the tests sits under COOLPILOT_SYSFS_ROOT.
std::optional<QHash<QString, QString>> processEnv(uint uid, const QStringList &names, const QString &having = {}) {
    const QString proc = sysfs::abs(QStringLiteral("proc"));
    QStringList pids;
    for (const QString &n : QDir(proc).entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        bool isNumber = false;
        n.toLongLong(&isNumber);
        if (isNumber) pids.append(n);
    }
    std::sort(pids.begin(), pids.end(), [](const QString &a, const QString &b) { return a.toLongLong() < b.toLongLong(); });
    for (const QString &pid : pids) {
        const QString dir = proc + QLatin1Char('/') + pid;
        if (QFileInfo(dir).ownerId() != uid) continue;
        if (!names.isEmpty()) {
            QFile comm(dir + QStringLiteral("/comm"));
            if (!comm.open(QIODevice::ReadOnly) || !names.contains(QString::fromUtf8(comm.readAll()).trimmed())) continue;
        }
        QFile environ(dir + QStringLiteral("/environ"));
        if (!environ.open(QIODevice::ReadOnly)) continue;
        QHash<QString, QString> env;
        for (const QByteArray &part : environ.readAll().split('\0')) {
            const int eq = part.indexOf('=');
            if (eq >= 0) env.insert(QString::fromUtf8(part.left(eq)), QString::fromUtf8(part.mid(eq + 1)));
        }
        if (having.isEmpty() || !env.value(having).isEmpty()) return env;
    }
    return std::nullopt;
}

// WAYLAND_DISPLAY=wayland-N for the first compositor socket in the runtime folder
QStringList wayland(const QString &rundir) {
    QStringList names = QDir(rundir).entryList({QStringLiteral("wayland-*")}, QDir::AllEntries | QDir::System | QDir::NoDotAndDotDot);
    std::sort(names.begin(), names.end());
    for (const QString &n : names)
        if (!n.endsWith(QStringLiteral(".lock"))) return {QStringLiteral("WAYLAND_DISPLAY=") + n};
    return {};
}

QStringList picked(const QHash<QString, QString> &env, const QStringList &keys) {
    QStringList out;
    for (const QString &k : keys)
        if (!env.value(k).isEmpty()) out.append(k + QLatin1Char('=') + env.value(k));
    return out;
}

}  // namespace

std::optional<Found> find() {
    for (const auto &s : session::sessions()) {
        const uint uid = s.first;
        const QString rundir = s.second;
        if (session::hyprSignaturePublic(rundir)) return Found{&hyprland, {uid, rundir, {}}};
        QFileInfoList socks = QDir(rundir).entryInfoList({QStringLiteral("sway-ipc.*.sock")}, QDir::AllEntries | QDir::System | QDir::NoDotAndDotDot);
        if (!socks.isEmpty()) {
            std::sort(socks.begin(), socks.end(), [](const QFileInfo &a, const QFileInfo &b) { return a.lastModified() < b.lastModified(); });
            return Found{&sway, {uid, rundir, QStringList{QStringLiteral("SWAYSOCK=") + socks.last().absoluteFilePath()} + wayland(rundir)}};
        }
        if (processEnv(uid, {QStringLiteral("gnome-shell"), QStringLiteral("mutter")}) && onPath(QStringLiteral("gdbus")))
            return std::nullopt;   // GNOME: the next step
        if (const auto env = processEnv(uid, {QStringLiteral("plasmashell"), QStringLiteral("kwin_wayland"), QStringLiteral("kwin_x11")});
            env && onPath(QStringLiteral("kscreen-doctor")))
            return Found{&kde, {uid, rundir, wayland(rundir) + picked(*env, {QStringLiteral("WAYLAND_DISPLAY"), QStringLiteral("DISPLAY"), QStringLiteral("XAUTHORITY")})}};
        if (wayland(rundir).isEmpty() && onPath(QStringLiteral("xrandr"))) {   // on Wayland, xrandr only sees a pretend X server
            if (const auto env = processEnv(uid, {}, QStringLiteral("DISPLAY")))
                return Found{&x11, {uid, rundir, picked(*env, {QStringLiteral("DISPLAY"), QStringLiteral("XAUTHORITY")})}};
        }
    }
    return std::nullopt;
}

}  // namespace displays
