#include "session.h"
#include "watcher.h"

#include "config.h"
#include "pyformat.h"
#include "sysfs.h"
#include "tuning.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QProcess>
#include <QProcessEnvironment>
#include <QElapsedTimer>
#include <QStandardPaths>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QRegularExpression>
#include <QStandardPaths>
#include <algorithm>
#include <grp.h>
#include <pwd.h>
#include <sys/types.h>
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

// hyprctl won't find the running instance without the signature: a folder in $XDG_RUNTIME_DIR/hypr, preferring one still running
static std::optional<QString> hyprSignature(const QString &rundir) {
    QFileInfoList sigs = QDir(rundir + QStringLiteral("/hypr")).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
    if (sigs.isEmpty()) return std::nullopt;
    std::sort(sigs.begin(), sigs.end(), [](const QFileInfo &a, const QFileInfo &b) { return a.lastModified() > b.lastModified(); });
    for (const QFileInfo &i : sigs)
        if (hyprRunning(i.absoluteFilePath())) return i.fileName();
    return sigs.first().fileName();
}

std::optional<QPair<uint, QString>> findHyprland() {
    for (const auto &s : sessions())
        if (hyprSignature(s.second)) return s;
    return std::nullopt;
}

std::optional<QString> hyprSignaturePublic(const QString &rundir) { return hyprSignature(rundir); }

QString home(uint uid) {
    const QByteArray over = qgetenv("COOLPILOT_SESSION_HOME");
    if (!over.isEmpty()) return QString::fromLocal8Bit(over);
    const passwd *pw = ::getpwuid(uid);
    return pw ? QString::fromLocal8Bit(pw->pw_dir) : QString();
}

std::optional<Run> runAsUser(uint uid, const QString &rundir, const QStringList &cmd, const QStringList &extraEnv, int timeoutMs) {
    if (cmd.isEmpty()) return std::nullopt;
    const passwd *pw = ::getpwuid(uid);
    const QString homeDir = home(uid);
    if (!pw || homeDir.isEmpty()) return std::nullopt;
    const gid_t gid = pw->pw_gid;
    const QString program = QStandardPaths::findExecutable(cmd.first());
    if (program.isEmpty()) return std::nullopt;
    // the environment is built, not inherited: the service's own (a unit's, root's) isn't the user's
    QProcessEnvironment env;
    const QString path = qEnvironmentVariable("PATH", QStringLiteral("/usr/local/bin:/usr/bin:/bin"));
    env.insert(QStringLiteral("PATH"), path);
    env.insert(QStringLiteral("HOME"), homeDir);
    env.insert(QStringLiteral("XDG_RUNTIME_DIR"), rundir);
    env.insert(QStringLiteral("DBUS_SESSION_BUS_ADDRESS"), QStringLiteral("unix:path=%1/bus").arg(rundir));
    for (const QString &kv : extraEnv) env.insert(kv.section(QLatin1Char('='), 0, 0), kv.section(QLatin1Char('='), 1));
    QProcess p;
    p.setProcessEnvironment(env);
    p.setStandardInputFile(QProcess::nullDevice());
    p.setProcessChannelMode(QProcess::SeparateChannels);
    if (::geteuid() == 0 && uid != 0) {
        // in the child, before exec: leave root's groups first, then the group, then the user (the order matters: after setuid there is no right to change either)
        p.setChildProcessModifier([uid, gid]() {
            if (::setgroups(0, nullptr) != 0 || ::setgid(gid) != 0 || ::setuid(uid) != 0) ::_exit(126);
        });
    }
    p.start(program, cmd.mid(1));
    if (!p.waitForStarted(timeoutMs)) return std::nullopt;
    QByteArray out;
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
    }
    out += p.readAllStandardOutput();
    return Run{p.exitStatus() == QProcess::NormalExit ? p.exitCode() : -1, QString::fromUtf8(out)};
}

std::optional<Run> hyprctl(uint uid, const QString &rundir, const QStringList &args) {
    const auto sig = hyprSignature(rundir);
    if (!sig) return std::nullopt;
    return runAsUser(uid, rundir, QStringList{QStringLiteral("hyprctl")} + args, {QStringLiteral("HYPRLAND_INSTANCE_SIGNATURE=") + *sig});
}

}  // namespace session

namespace nightLight {

static const QStringList MODES{"off", "permanent", "schedule"};

static QJsonObject defaults() {
    return {{"mode", "off"}, {"permanent_temp", 4000}, {"day_temp", 6500}, {"day_time", "07:00"}, {"night_temp", 4000}, {"night_time", "20:00"}};
}

QJsonObject checkSaved(const QJsonValue &saved) {
    if (!saved.isObject()) throw Failure{QStringLiteral("the night light setup is malformed")};
    const QJsonObject in = saved.toObject(), def = defaults();
    QJsonObject cfg;
    for (auto it = def.begin(); it != def.end(); ++it) cfg[it.key()] = in.contains(it.key()) ? in[it.key()] : it.value();
    const QString mode = cfg["mode"].toString();
    if (!cfg["mode"].isString() || !MODES.contains(mode)) throw Failure{QStringLiteral("mode must be one of ('off', 'permanent', 'schedule')")};
    for (const char *k : {"permanent_temp", "day_temp", "night_temp"}) {
        qint64 t = 0;
        if (!py::wholeNumber(cfg[QLatin1String(k)], &t) || t < 1000 || t > 6500) throw Failure{QStringLiteral("%1 must be between 1000 and 6500").arg(QLatin1String(k))};
    }
    static const QRegularExpression time(QStringLiteral("^([01]\\d|2[0-3]):[0-5]\\d$"));
    for (const char *k : {"day_time", "night_time"})
        if (!cfg[QLatin1String(k)].isString() || !time.match(cfg[QLatin1String(k)].toString()).hasMatch()) throw Failure{QStringLiteral("%1 must be HH:MM").arg(QLatin1String(k))};
    if (mode == QLatin1String("schedule") && cfg["day_time"] == cfg["night_time"]) throw Failure{QStringLiteral("day and night times can't be the same")};
    return cfg;
}

QJsonObject restore(const QJsonObject &cfg) {
    const QString was = config::get()["nightlight"].toObject().value(QStringLiteral("mode")).toString(QStringLiteral("off"));
    config::update({{"nightlight", cfg}});
    if (cfg["mode"].toString() == QLatin1String("off") && was == QLatin1String("off")) return {};
    if (!session::findHyprland()) return {{"nightlight", "skipped: no Hyprland session"}};
    // switching it on a running desktop is the part that works inside the user's session: phase 2e
    return {{"nightlight", "error: this service can't switch the night light yet"}};
}

}  // namespace nightLight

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
        const QJsonObject mine = s["items"].toObject()[k.id].toObject();
        for (auto it = mine.begin(); it != mine.end(); ++it) o[it.key()] = it.value();
        items.append(o);
    }
    QJsonArray tools;
    for (const char *t : {"notify-send", "gdbus", "busctl"})
        if (!QStandardPaths::findExecutable(QLatin1String(t)).isEmpty()) tools.append(QLatin1String(t));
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

// Record an alert in the short list the window shows. (Showing it on the desktop is the session's job: phase 2e. `sent` stays null.)
static void fire(const watch::Alert &a) {
    const QString id = QStringLiteral("%1-%2").arg(a.kind).arg(static_cast<qint64>(a.ts * 1000));
    QJsonArray recent{QJsonObject{{"id", id}, {"kind", a.kind}, {"ts", a.ts}, {"title", a.title}, {"body", a.body}, {"critical", a.critical}, {"sent", QJsonValue::Null}}};
    for (const QJsonValue &v : config::get()["alerts_recent"].toArray())
        if (v.toObject()["id"].toString() != id && recent.size() < 30) recent.append(v);
    config::update({{"alerts_recent", recent}});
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
}

void crashHappened(const QJsonObject &event) {
    const QJsonObject cfg = config::get();
    const double now = static_cast<double>(QDateTime::currentMSecsSinceEpoch()) / 1000.0;
    const QString boot = event["boot"].toString();
    const auto a = watch::crashAlert(boot, event["end"].toDouble(), now, isOn(QStringLiteral("crash")),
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
