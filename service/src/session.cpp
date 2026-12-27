#include "session.h"
#include "timestamp.h"
#include "watcher.h"

#include "config.h"
#include "jsonutil.h"
#include "pyformat.h"
#include "sysfs.h"
#include "tools.h"
#include "tuning.h"

#include <QTimer>
#include <memory>
#include <cmath>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QProcess>
#include <QProcessEnvironment>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <functional>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QRegularExpression>
#include <QStandardPaths>
#include <algorithm>
#include <cerrno>
#include <fcntl.h>
#include <grp.h>
#include <pwd.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <vector>
#include <unistd.h>

namespace session {

static QString g_runUser = QStringLiteral("/run/user");
void setRunUser(const QString &dir) { g_runUser = dir; }

QList<QPair<uint, QString>> sessions() {
    QList<QPair<uint, QString>> out;
    const uint me = ::geteuid();
    QStringList names = QDir(g_runUser).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    std::sort(names.begin(), names.end());
    for (const QString &name : names) {
        bool isNumber = false;
        const uint uid = name.toUInt(&isNumber);
        if (!isNumber) continue;
        // root: every real user (not gdm/sddm greeters); a normal user: only themselves
        if ((me == 0 ? uid >= 1000 : uid == me) && QFileInfo::exists(g_runUser + QLatin1Char('/') + name + QStringLiteral("/bus")))
            out.append({uid, g_runUser + QLatin1Char('/') + name});
    }
    return out;
}

static bool hyprRunning(const QString &folder) {
    QFile f(folder + QStringLiteral("/hyprland.lock"));
    if (!f.open(QIODevice::ReadOnly)) return false;
    bool ok = false;
    const qint64 pid = f.readLine().trimmed().toLongLong(&ok);
    return ok && QFileInfo(QStringLiteral("/proc/%1").arg(pid)).isDir();
}

std::optional<QString> hyprSignature(const QString &rundir) {
    QFileInfoList sigs = QDir(rundir + QStringLiteral("/hypr")).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
    if (sigs.isEmpty()) return std::nullopt;
    std::sort(sigs.begin(), sigs.end(), [](const QFileInfo &a, const QFileInfo &b) { return a.lastModified() > b.lastModified(); });
    for (const QFileInfo &i : sigs)
        if (hyprRunning(i.absoluteFilePath())) return i.fileName();
    return sigs.first().fileName();
}

QString waylandSocket(const QString &rundir) {
    QStringList names = QDir(rundir).entryList({QStringLiteral("wayland-*")}, QDir::AllEntries | QDir::System | QDir::NoDotAndDotDot);
    std::sort(names.begin(), names.end());
    for (const QString &n : names)
        if (!n.endsWith(QStringLiteral(".lock"))) return n;
    return {};
}

QString processName(const QString &procDir) {
    QFile comm(procDir + QStringLiteral("/comm"));
    return comm.open(QIODevice::ReadOnly) ? QString::fromUtf8(comm.readAll()).trimmed() : QString();
}

std::optional<QHash<QString, QString>> processEnvironment(const QString &procDir) {
    QFile environ(procDir + QStringLiteral("/environ"));
    if (!environ.open(QIODevice::ReadOnly)) return std::nullopt;
    QHash<QString, QString> env;
    for (const QByteArray &part : environ.readAll().split('\0')) {
        const int eq = part.indexOf('=');
        if (eq >= 0) env.insert(QString::fromUtf8(part.left(eq)), QString::fromUtf8(part.mid(eq + 1)));
    }
    return env;
}

std::optional<QPair<uint, QString>> findHyprland() {
    for (const auto &s : sessions())
        if (hyprSignature(s.second)) return s;
    return std::nullopt;
}

QString home(uint uid) {
    const QByteArray over = qgetenv("COOLPILOT_SESSION_HOME");
    if (!over.isEmpty()) return QString::fromLocal8Bit(over);
    const passwd *pw = ::getpwuid(uid);
    return pw ? QString::fromLocal8Bit(pw->pw_dir) : QString();
}

// The environment a program of uid's session gets: built, not inherited (the service's own, a unit's or root's, isn't the user's)
static QProcessEnvironment sessionEnvironment(const QString &homeDir, const QString &rundir, const QStringList &extraEnv) {
    QProcessEnvironment env;
    env.insert(QStringLiteral("PATH"), qEnvironmentVariable("PATH", QStringLiteral("/usr/local/bin:/usr/bin:/bin")));
    env.insert(QStringLiteral("HOME"), homeDir);
    env.insert(QStringLiteral("XDG_RUNTIME_DIR"), rundir);
    env.insert(QStringLiteral("DBUS_SESSION_BUS_ADDRESS"), QStringLiteral("unix:path=%1/bus").arg(rundir));
    for (const QString &kv : extraEnv) env.insert(kv.section(QLatin1Char('='), 0, 0), kv.section(QLatin1Char('='), 1));
    return env;
}

// In the child, before exec: leave root's groups first, then the group, then the user (after setuid there is no right to change either)
static std::function<void()> dropToUser(uint uid, gid_t gid) {
    if (::geteuid() != 0 || uid == 0) return {};
    return [uid, gid]() {
        if (::setgroups(0, nullptr) != 0 || ::setgid(gid) != 0 || ::setuid(uid) != 0) ::_exit(126);
    };
}

bool startAsUser(uint uid, const QString &rundir, const QStringList &cmd, const QStringList &extraEnv) {
    if (cmd.isEmpty()) return false;
    const passwd *pw = ::getpwuid(uid);
    const QString homeDir = home(uid);
    if (!pw || homeDir.isEmpty()) return false;
    const QString program = QStandardPaths::findExecutable(cmd.first());
    if (program.isEmpty()) return false;
    const gid_t gid = pw->pw_gid;
    const bool drop = ::geteuid() == 0 && uid != 0;

    // Everything the child needs is made before the fork: after it only plain system calls are safe.
    // Plain POSIX and not a QProcess: a QProcess that is still running is killed when it is destroyed (when the service or `--apply` ends), and Qt's
    // startDetached doesn't run the privilege drop before Qt 6.12 (tried on 6.4.2). Python's Popen(start_new_session=True) outlives its parent too.
    QList<QByteArray> argvStore, envStore;
    argvStore.append(QFile::encodeName(program));
    for (const QString &a : cmd.mid(1)) argvStore.append(a.toLocal8Bit());
    for (const QString &kv : sessionEnvironment(homeDir, rundir, extraEnv).toStringList()) envStore.append(kv.toLocal8Bit());
    std::vector<char *> argv, envp;
    for (QByteArray &a : argvStore) argv.push_back(a.data());
    argv.push_back(nullptr);
    for (QByteArray &e : envStore) envp.push_back(e.data());
    envp.push_back(nullptr);

    int report[2];   // the child writes its errno here if the program can't be started; the pipe closes by itself when it can
    if (::pipe2(report, O_CLOEXEC) != 0) return false;
    const pid_t first = ::fork();
    if (first < 0) {
        ::close(report[0]);
        ::close(report[1]);
        return false;
    }
    if (first == 0) {
        // a session of its own, then a second fork so nothing is left for the service to wait for or to kill
        ::setsid();
        const pid_t second = ::fork();
        if (second != 0) ::_exit(second < 0 ? 127 : 0);
        const int nul = ::open("/dev/null", O_RDWR);
        if (nul >= 0) {
            ::dup2(nul, 0);
            ::dup2(nul, 1);
            ::dup2(nul, 2);
        }
        int err = 0;
        if (drop && (::setgroups(0, nullptr) != 0 || ::setgid(gid) != 0 || ::setuid(uid) != 0)) err = EPERM;
        else {
            ::execve(argv[0], argv.data(), envp.data());
            err = errno;
        }
        const ssize_t ignored = ::write(report[1], &err, sizeof err);
        (void)ignored;
        ::_exit(127);
    }
    ::close(report[1]);
    int status = 0;
    while (::waitpid(first, &status, 0) < 0 && errno == EINTR) {}
    int err = 0;
    const ssize_t got = ::read(report[0], &err, sizeof err);   // returns when the program has been started (the pipe closes on exec)
    ::close(report[0]);
    return WIFEXITED(status) && WEXITSTATUS(status) == 0 && got <= 0;
}

std::optional<Run> runAsUser(uint uid, const QString &rundir, const QStringList &cmd, const QStringList &extraEnv, int timeoutMs) {
    if (cmd.isEmpty()) return std::nullopt;
    const passwd *pw = ::getpwuid(uid);
    const QString homeDir = home(uid);
    if (!pw || homeDir.isEmpty()) return std::nullopt;
    const gid_t gid = pw->pw_gid;
    const QString program = QStandardPaths::findExecutable(cmd.first());
    if (program.isEmpty()) return std::nullopt;
    QProcess p;
    p.setProcessEnvironment(sessionEnvironment(homeDir, rundir, extraEnv));
    p.setStandardInputFile(QProcess::nullDevice());
    p.setProcessChannelMode(QProcess::SeparateChannels);
    if (const auto drop = dropToUser(uid, gid)) p.setChildProcessModifier(drop);
    p.start(program, cmd.mid(1));
    if (!p.waitForStarted(timeoutMs)) return std::nullopt;
    QByteArray out, err;
    QElapsedTimer clock;
    clock.start();
    while (p.state() != QProcess::NotRunning) {
        const int left = timeoutMs - static_cast<int>(clock.elapsed());
        if (left <= 0) {
            p.kill();
            p.waitForFinished(500);
            return std::nullopt;
        }
        p.waitForReadyRead(std::min(left, 100));
        out += p.readAllStandardOutput();
        err += p.readAllStandardError();
    }
    out += p.readAllStandardOutput();
    err += p.readAllStandardError();
    return Run{p.exitStatus() == QProcess::NormalExit ? p.exitCode() : -1, QString::fromUtf8(out), QString::fromUtf8(err)};
}

void runAsUserAsync(uint uid, const QString &rundir, const QStringList &cmd, int timeoutMs, std::function<void(bool ok)> done) {
    const passwd *pw = ::getpwuid(uid);
    const QString homeDir = home(uid);
    const QString program = cmd.isEmpty() ? QString() : QStandardPaths::findExecutable(cmd.first());
    if (!pw || homeDir.isEmpty() || program.isEmpty()) {
        QTimer::singleShot(0, [done] { done(false); });
        return;
    }
    auto *p = new QProcess(QCoreApplication::instance());   // the app owns it: stopping the service while a tool runs frees (and kills) it
    auto finished = std::make_shared<bool>(false);
    auto finish = [p, finished, done](bool ok) {
        if (*finished) return;
        *finished = true;
        p->deleteLater();
        done(ok);
    };
    p->setProcessEnvironment(sessionEnvironment(homeDir, rundir, {}));
    p->setStandardInputFile(QProcess::nullDevice());
    p->setProcessChannelMode(QProcess::MergedChannels);
    if (const auto drop = dropToUser(uid, pw->pw_gid)) p->setChildProcessModifier(drop);
    QObject::connect(p, &QProcess::readyRead, p, [p] { p->readAll(); });   // never let a full pipe hold it up
    QObject::connect(p, &QProcess::finished, p, [p, finish](int code, QProcess::ExitStatus st) { finish(st == QProcess::NormalExit && code == 0); });
    QObject::connect(p, &QProcess::errorOccurred, p, [finish](QProcess::ProcessError e) { if (e == QProcess::FailedToStart) finish(false); });
    QTimer::singleShot(timeoutMs, p, [p, finish] {
        if (p->state() != QProcess::NotRunning) p->kill();
        finish(false);
    });
    p->start(program, cmd.mid(1));
}

std::optional<Run> hyprctl(uint uid, const QString &rundir, const QStringList &args) {
    const auto sig = hyprSignature(rundir);
    if (!sig) return std::nullopt;
    return runAsUser(uid, rundir, QStringList{QStringLiteral("hyprctl")} + args, {QStringLiteral("HYPRLAND_INSTANCE_SIGNATURE=") + *sig});
}

}  // namespace session

namespace alerts {

struct Kind {
    QString id, label, help, unit;
    int threshold = 0, min = 0, max = 0;
    bool hasThreshold = false;
};

static const QList<Kind> &kinds() {
    static const QList<Kind> k{
        {"cpu_hot", "CPU too hot", "When the CPU stays at or above this temperature for a few seconds.", "°C", 90, 70, 105, true},
        {"battery_low", "Battery low", "When the battery drops to this level while the charger is unplugged.", "%", 20, 5, 50, true},
        {"stability_off", "Stability mode switched off", "When Stability mode turns off, so the freeze protection isn't active any more.", "", 0, 0, 0, false},
        {"crash", "Freeze or unexpected restart", "After the laptop comes back from a freeze or reset, with a link to what the black box recorded.", "", 0, 0, 0, false}};
    return k;
}

bool isKind(const QString &kind) {
    for (const Kind &k : kinds())
        if (k.id == kind) return true;
    return false;
}

// Effective settings: defaults overlaid with what the user changed
static QJsonObject settings() {
    const QJsonObject stored = config::get()["alerts"].toObject();
    const QJsonObject userItems = stored["items"].toObject();
    QJsonObject items;
    for (const Kind &k : kinds()) {
        const QJsonObject user = userItems[k.id].toObject();
        QJsonObject item{{"enabled", !(user.contains(QStringLiteral("enabled")) && user["enabled"].isBool() && !user["enabled"].toBool())}};
        if (k.hasThreshold) {
            qint64 t = k.threshold;
            const bool whole = py::wholeNumber(user.contains(QStringLiteral("threshold")) ? user["threshold"] : QJsonValue(k.threshold), &t);
            item["threshold"] = whole && t >= k.min && t <= k.max ? t : static_cast<qint64>(k.threshold);
        }
        items[k.id] = item;
    }
    return {{"enabled", !(stored.contains(QStringLiteral("enabled")) && stored["enabled"].isBool() && !stored["enabled"].toBool())}, {"items", items}};
}

QJsonObject normalize(const QJsonObject &body) {
    QJsonObject cur = settings();
    if (body.contains(QStringLiteral("enabled"))) {
        if (!body["enabled"].isBool()) throw Failure{QStringLiteral("enabled must be true or false")};
        cur["enabled"] = body["enabled"];
    }
    QJsonObject items = cur["items"].toObject();
    const QJsonObject upd = body["items"].toObject();
    for (auto it = upd.begin(); it != upd.end(); ++it) {
        const Kind *spec = nullptr;
        for (const Kind &k : kinds())
            if (k.id == it.key()) spec = &k;
        if (!spec || !it.value().isObject()) throw Failure{QStringLiteral("unknown alert '%1'").arg(it.key())};
        const QJsonObject u = it.value().toObject();
        QJsonObject item = items[it.key()].toObject();
        if (u.contains(QStringLiteral("enabled"))) {
            if (!u["enabled"].isBool()) throw Failure{QStringLiteral("%1: enabled must be true or false").arg(spec->label)};
            item["enabled"] = u["enabled"];
        }
        if (u.contains(QStringLiteral("threshold"))) {
            if (!spec->hasThreshold) throw Failure{QStringLiteral("%1 has no threshold").arg(spec->label)};
            qint64 t = 0;
            if (!py::wholeNumber(u["threshold"], &t) || t < spec->min || t > spec->max)
                throw Failure{QStringLiteral("%1: threshold must be %2-%3 %4").arg(spec->label).arg(spec->min).arg(spec->max).arg(spec->unit)};
            item["threshold"] = t;
        }
        items[it.key()] = item;
    }
    cur["items"] = items;
    return cur;
}

QJsonObject state() {
    const QJsonObject s = settings();
    QJsonArray items;
    for (const Kind &k : kinds()) {
        QJsonObject o{{"kind", k.id}, {"label", k.label}, {"help", k.help}};
        if (k.hasThreshold) { o["threshold"] = k.threshold; o["min"] = k.min; o["max"] = k.max; o["unit"] = k.unit; }
        json::merge(o, s["items"].toObject()[k.id].toObject());
        items.append(o);
    }
    QJsonArray tools;
    for (const char *t : {"notify-send", "gdbus", "busctl"})
        if (::tools::onPath(QLatin1String(t))) tools.append(QLatin1String(t));
    QJsonValue recent = config::get()["alerts_recent"];
    return {{"enabled", s["enabled"]}, {"items", items}, {"recent", recent.isArray() ? recent : QJsonValue(QJsonArray())},
            {"desktops", static_cast<int>(session::sessions().size())}, {"tools", tools}};
}

QJsonObject update(const QJsonObject &body) {
    config::update({{"alerts", normalize(body)}});
    return state();
}

void clearRecent() { config::update({{"alerts_recent", QJsonArray()}}); }

bool isOn(const QString &kind) {
    const QJsonObject s = settings();
    return s["enabled"].toBool() && s["items"].toObject()[kind].toObject()["enabled"].toBool();
}

// ---- showing an alert on the desktop

static const int SHOW_MS = 15000;           // how long a normal pop-up stays
static const int RECENT_MAX = 30;
static const double PENDING_MAX_AGE = 3600;  // an alert that found no desktop is retried for an hour


// The notification tools to try, in order. Omarchy hides notifications in quiet mode, except critical ones from a sender named exactly
// "notify-send": a low battery must not be swallowed by that. (COOLPILOT_OMARCHY_SHELL replaces the folder that says it is Omarchy, for tests.)
static QList<QStringList> commands(const QString &title, const QString &body, bool critical, bool bypassQuiet) {
    QString app = QStringLiteral("CoolPilot");
    const QByteArray omarchy = qgetenv("COOLPILOT_OMARCHY_SHELL");
    if (bypassQuiet && critical && QFileInfo(omarchy.isNull() ? QStringLiteral("/usr/share/omarchy/shell") : QString::fromUtf8(omarchy)).isDir())
        app = QStringLiteral("notify-send");
    const QString urgency = critical ? QStringLiteral("critical") : QStringLiteral("normal");
    const QString timeout = critical ? QStringLiteral("0") : QString::number(SHOW_MS);   // 0 = stays until dismissed (freedesktop spec)
    const QString level = critical ? QStringLiteral("2") : QStringLiteral("1");
    QList<QStringList> cmds;
    if (tools::onPath(QStringLiteral("notify-send")))
        cmds.append({"notify-send", "-a", app, "-i", "coolpilot", "-u", urgency, "-t", timeout, title, body});
    if (tools::onPath(QStringLiteral("gdbus")))
        cmds.append({"gdbus", "call", "--session", "--dest", "org.freedesktop.Notifications", "--object-path", "/org/freedesktop/Notifications",
                     "--method", "org.freedesktop.Notifications.Notify", app, "0", "coolpilot", title, body, "[]",
                     QStringLiteral("{'urgency': <byte %1>}").arg(level), timeout});
    if (tools::onPath(QStringLiteral("busctl")))
        cmds.append({"busctl", "--user", "call", "org.freedesktop.Notifications", "/org/freedesktop/Notifications", "org.freedesktop.Notifications",
                     "Notify", "susssasa{sv}i", app, "0", "coolpilot", title, body, "0", "1", "urgency", "y", level, timeout});
    return cmds;
}

// Show one notification on one user's desktop: the tool that worked, or empty
static QString sendOne(uint uid, const QString &rundir, const QString &title, const QString &body, bool critical, bool bypassQuiet) {
    for (const QStringList &cmd : commands(title, body, critical, bypassQuiet)) {
        const auto r = session::runAsUser(uid, rundir, cmd);
        if (r && r->exitCode == 0) return cmd.first();
    }
    return {};
}

static QJsonObject deliver(const QString &title, const QString &body, bool critical = false, bool bypassQuiet = false) {
    int sent = 0;
    QStringList tools;
    for (const auto &s : session::sessions()) {
        const QString tool = sendOne(s.first, s.second, title, body, critical, bypassQuiet);
        if (tool.isEmpty()) continue;
        ++sent;
        if (!tools.contains(tool)) tools.append(tool);
    }
    tools.sort();
    return {{"sent", sent}, {"via", QJsonArray::fromStringList(tools)}};
}

QJsonObject test() {
    QJsonObject r = deliver(QStringLiteral("CoolPilot test alert"), QStringLiteral("Desktop alerts work. You can change them on the Alerts page."));
    if (r["sent"].toInt() == 0)
        r["error"] = session::sessions().isEmpty() ? QStringLiteral("no logged-in desktop session found") : QStringLiteral("no desktop session could show it");
    return r;
}

// ---- the recent list, and trying again for alerts nobody saw

static QList<QJsonObject> &pending() {
    static QList<QJsonObject> p;
    return p;
}

static void remember(const QJsonObject &alert) {
    QJsonArray recent{alert};
    for (const QJsonValue &v : config::get()["alerts_recent"].toArray())
        if (v.toObject()["id"].toString() != alert["id"].toString() && recent.size() < RECENT_MAX) recent.append(v);
    config::update({{"alerts_recent", recent}});
}

// Try the tools one after another on one desktop without holding the service up (Python does it from a thread of its own)
static void sendOneAsync(uint uid, const QString &rundir, QList<QStringList> cmds, std::function<void(QString tool)> done) {
    if (cmds.isEmpty()) {
        done({});
        return;
    }
    const QStringList cmd = cmds.takeFirst();
    session::runAsUserAsync(uid, rundir, cmd, 5000, [=](bool ok) {
        if (ok) done(cmd.first());
        else sendOneAsync(uid, rundir, cmds, done);
    });
}

// Every desktop in turn; `done(sent)` when the last one answered
static void deliverAsync(QList<QPair<uint, QString>> sessionsLeft, QJsonObject alert, int sent, std::function<void(int)> done) {
    if (sessionsLeft.isEmpty()) {
        done(sent);
        return;
    }
    const auto s = sessionsLeft.takeFirst();
    sendOneAsync(s.first, s.second, commands(alert["title"].toString(), alert["body"].toString(), alert["critical"].toBool(), alert["kind"].toString() == QLatin1String("battery_low")),
                 [=](QString tool) { deliverAsync(sessionsLeft, alert, sent + (tool.isEmpty() ? 0 : 1), done); });
}

static void deliverLater(QJsonObject alert) {
    QTimer::singleShot(0, [alert]() mutable {
        deliverAsync(session::sessions(), alert, 0, [alert](int sent) mutable {
            if (sent > 0) {
                alert["sent"] = timestamp::now();
                remember(alert);
            } else if (timestamp::now() - alert["ts"].toDouble() < PENDING_MAX_AGE) {
                pending().append(alert);
            }
        });
    });
}

static void retryPending() {
    QList<QJsonObject> todo;
    for (const QJsonObject &a : pending())
        if (timestamp::now() - a["ts"].toDouble() < PENDING_MAX_AGE) todo.append(a);
    pending().clear();
    if (!todo.isEmpty() && !session::sessions().isEmpty()) {
        for (const QJsonObject &a : todo) deliverLater(a);
    } else {
        pending() = todo;
    }
}

// Record an alert in the short list the window shows, and show it on the desktop
static void fire(const watch::Alert &a) {
    const QString id = QStringLiteral("%1-%2").arg(a.kind).arg(static_cast<qint64>(a.ts * 1000));
    const QJsonObject alert{{"id", id}, {"kind", a.kind}, {"ts", a.ts}, {"title", a.title}, {"body", a.body}, {"critical", a.critical}, {"sent", QJsonValue::Null}};
    remember(alert);
    deliverLater(alert);
}

void watchReading(const QJsonObject &s) {
    static watch::Watcher watcher;
    const QJsonObject cfg = settings();
    const QJsonObject items = cfg["items"].toObject();
    watch::Rules rules;
    rules.all = cfg["enabled"].toBool();
    rules.cpuHot = items["cpu_hot"].toObject()["enabled"].toBool();
    rules.cpuLimit = items["cpu_hot"].toObject()["threshold"].toInt();
    rules.batteryLow = items["battery_low"].toObject()["enabled"].toBool();
    rules.batteryLimit = items["battery_low"].toObject()["threshold"].toInt();
    rules.stabilityOff = items["stability_off"].toObject()["enabled"].toBool();
    watch::Reading r;
    if (s["cpu_temp"].isDouble()) r.cpuTemp = s["cpu_temp"].toDouble();
    if (s["bat_pct"].isDouble()) r.batteryPercent = static_cast<qint64>(s["bat_pct"].toDouble());
    r.onAc = py::truthy(s["ac"]);
    r.stabilityOn = py::truthy(s["stability"]);
    for (const watch::Alert &a : watcher.check(r, s["ts"].toDouble(), rules)) fire(a);
    static double lastRetry = 0;   // a minute (COOLPILOT_ALERT_RETRY_SECONDS replaces it, for tests)
    static const double every = [] { bool ok = false; const double v = qEnvironmentVariable("COOLPILOT_ALERT_RETRY_SECONDS").toDouble(&ok); return ok ? qMax(0.05, v) : 60.0; }();
    const double t = timestamp::now();
    if (lastRetry > 0 && std::floor(t / every) != std::floor(lastRetry / every)) retryPending();
    lastRetry = t;
}

void crashHappened(const QJsonObject &event) {
    const QJsonObject cfg = config::get();
    const QString boot = event["boot"].toString();
    const auto a = watch::crashAlert(boot, event["end"].toDouble(), timestamp::now(), isOn(QStringLiteral("crash")),
                                     cfg["crash_alerted"].toString(), cfg["crash_seen"].toString());
    if (!a) return;
    config::update({{"crash_alerted", boot}});
    fire(*a);
}

}  // namespace alerts

namespace device {

static const QHash<QString, QString> &vendors() {
    static const QHash<QString, QString> v{{"asustek", "ASUS"}, {"lenovo", "Lenovo"}, {"hewlett", "HP"}, {"hp", "HP"}, {"dell", "Dell"}, {"micro-star", "MSI"},
                                           {"acer", "Acer"}, {"gigabyte", "Gigabyte"}, {"razer", "Razer"}, {"samsung", "Samsung"}, {"microsoft", "Microsoft"},
                                           {"framework", "Framework"}, {"tuxedo", "TUXEDO"}, {"system76", "System76"}, {"huawei", "Huawei"}, {"xiaomi", "Xiaomi"}};
    return v;
}
static bool placeholder(const QString &s) {
    static const QStringList p{"", "to be filled by o.e.m.", "system product name", "system manufacturer", "default string", "not applicable", "none", "system version", "0123456789"};
    return p.contains(s.toLower());
}

QString cpuModel() {
    for (const QString &ln : sysfs::read(QStringLiteral("proc/cpuinfo")).value_or(QString()).split(QLatin1Char('\n')))
        if (ln.startsWith(QLatin1String("model name"))) return ln.section(QLatin1Char(':'), 1).trimmed();
    return {};
}

QString name() {
    auto r = [](const char *f) { return sysfs::read(QStringLiteral("sys/class/dmi/id/") + QLatin1String(f)).value_or(QString()).trimmed(); };
    QString vendor = r("sys_vendor"), product = r("product_name");
    const QString version = r("product_version");
    if (placeholder(vendor)) vendor.clear();
    if (placeholder(product)) product.clear();
    // Lenovo: product_name is a machine type ("82JU"), the model is in product_version
    if (vendor.toLower().startsWith(QLatin1String("lenovo")) && !placeholder(version)) product = version;
    // ASUS repeats the model code: "... FA507NVR_FA507NVR"
    QStringList words;
    for (const QString &w : product.split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
        const QStringList parts = w.split(QLatin1Char('_'));
        bool same = parts.size() > 1;
        for (const QString &p : parts) same = same && p == parts.first();
        words << (same ? parts.first() : w);
    }
    QString name = words.join(QLatin1Char(' '));
    QString shortName;
    for (auto it = vendors().begin(); it != vendors().end(); ++it)
        if (vendor.toLower().startsWith(it.key())) shortName = it.value();
    if (shortName.isEmpty() && !vendor.isEmpty()) shortName = vendor.section(QLatin1Char(' '), 0, 0);
    if (!shortName.isEmpty() && !name.toLower().startsWith(shortName.toLower())) name = (shortName + QLatin1Char(' ') + name).trimmed();
    return name.isEmpty() ? QStringLiteral("This laptop") : name;
}

}  // namespace device

namespace workspaces {

static const int SLOTS = 10;

// hyprctl -j <what>: the parsed answer, or an empty value when it failed
static QJsonValue ask(uint uid, const QString &rundir, const QString &what) {
    const auto r = session::hyprctl(uid, rundir, {QStringLiteral("-j"), what});
    if (!r || r->exitCode != 0) return {};
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(r->out.toUtf8(), &err);
    if (err.error != QJsonParseError::NoError) return {};
    return doc.isArray() ? QJsonValue(doc.array()) : doc.isObject() ? QJsonValue(doc.object()) : QJsonValue();
}

QJsonObject describe() {
    const auto found = session::findHyprland();
    if (!found) return {{"available", false}, {"workspaces", QJsonArray()}};
    const uint uid = found->first;
    const QString rundir = found->second;
    QHash<qint64, QJsonObject> known;
    for (const QJsonValue &w : ask(uid, rundir, QStringLiteral("workspaces")).toArray())
        if (w.isObject() && w.toObject().contains(QStringLiteral("id"))) known.insert(w.toObject()["id"].toInteger(), w.toObject());
    const QJsonArray clients = ask(uid, rundir, QStringLiteral("clients")).toArray();
    qint64 activeId = -1;
    for (const QJsonValue &m : ask(uid, rundir, QStringLiteral("monitors")).toArray())
        if (m.toObject()["focused"].toBool(false)) {
            activeId = m.toObject()["activeWorkspace"].toObject()["id"].toInteger(-1);
            break;
        }
    QJsonArray out;
    for (int n = 1; n <= SLOTS; ++n) {
        QJsonArray windows;
        for (const QJsonValue &cv : clients) {
            const QJsonObject c = cv.toObject();
            if (c["workspace"].toObject()["id"].toInteger(-1) != n) continue;
            QString title = c["title"].toString();
            if (title.isEmpty()) title = c["class"].toString();
            windows.append(QJsonObject{{"address", c["address"]}, {"title", title}, {"class", c["class"]}, {"floating", c["floating"].toBool(false)}});
        }
        const bool has = known.contains(n);
        out.append(QJsonObject{{"id", n}, {"monitor", has ? known[n]["monitor"] : QJsonValue(QJsonValue::Null)}, {"active", n == activeId}, {"windows", windows}});
    }
    return {{"available", true}, {"workspaces", out}};
}

static QPair<uint, QString> needSession() {
    const auto found = session::findHyprland();
    if (!found) throw Failure{QStringLiteral("no Hyprland session found")};
    return *found;
}

static void dispatch(const QPair<uint, QString> &s, const QString &expr) {
    // this Hyprland's `dispatch` takes a Lua expression, not the classic comma-separated form (docs/gotchas.md, 6)
    const auto r = session::hyprctl(s.first, s.second, {QStringLiteral("dispatch"), expr});
    if (!r || r->exitCode != 0) throw Failure{QStringLiteral("hyprctl dispatch failed")};
}

QJsonObject switchTo(qint64 workspace) {
    if (workspace < 1 || workspace > SLOTS) throw Failure{QStringLiteral("workspace must be 1-%1").arg(SLOTS)};
    dispatch(needSession(), QStringLiteral("hl.dsp.focus({workspace=\"%1\"})").arg(workspace));
    return describe();
}

QJsonObject move(const QString &address, qint64 workspace, bool follow) {
    if (workspace < 1 || workspace > SLOTS) throw Failure{QStringLiteral("workspace must be 1-%1").arg(SLOTS)};
    static const QRegularExpression addr(QStringLiteral("^0x[0-9a-fA-F]+$"));
    if (!addr.match(address).hasMatch()) throw Failure{QStringLiteral("invalid window address")};
    const auto s = needSession();
    // window="address:<addr>" is the selector: a bare address= field is silently ignored by Hyprland
    dispatch(s, QStringLiteral("hl.dsp.window.move({workspace=\"%1\", follow=%2, window=\"address:%3\"})")
                    .arg(workspace).arg(follow ? QStringLiteral("true") : QStringLiteral("false"), address));
    return describe();
}

}  // namespace workspaces
