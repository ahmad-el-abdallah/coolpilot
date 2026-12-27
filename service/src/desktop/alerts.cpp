#include "desktop/alerts.h"

#include "base/config.h"
#include "base/failure.h"
#include "base/jsonutil.h"
#include "base/pyformat.h"
#include "base/timestamp.h"
#include "base/tools.h"
#include "desktop/session.h"
#include "records/watcher.h"

#include <QFileInfo>
#include <QJsonArray>
#include <QTimer>

#include <cmath>
#include <functional>

namespace alerts {

namespace {

struct Kind {
    QString id, label, help, unit;
    int threshold = 0, min = 0, max = 0;
    bool hasThreshold = false;
};

const QList<Kind> &kinds() {
    static const QList<Kind> k{
        {"cpu_hot", "CPU too hot", "When the CPU stays at or above this temperature for a few seconds.", "°C", 90, 70,
         105, true},
        {"battery_low", "Battery low", "When the battery drops to this level while the charger is unplugged.", "%", 20,
         5, 50, true},
        {"stability_off", "Stability mode switched off",
         "When Stability mode turns off, so the freeze protection isn't active any more.", "", 0, 0, 0, false},
        {"crash", "Freeze or unexpected restart",
         "After the laptop comes back from a freeze or reset, with a link to what the black box recorded.", "", 0, 0, 0,
         false}};
    return k;
}

// Effective settings: defaults overlaid with what the user changed
QJsonObject settings() {
    const QJsonObject stored = config::get()["alerts"].toObject();
    const QJsonObject userItems = stored["items"].toObject();
    QJsonObject items;
    for (const Kind &k : kinds()) {
        const QJsonObject user = userItems[k.id].toObject();
        QJsonObject item{{"enabled", !(user.contains(QStringLiteral("enabled")) && user["enabled"].isBool() &&
                                       !user["enabled"].toBool())}};
        if (k.hasThreshold) {
            qint64 t = k.threshold;
            const bool whole = py::wholeNumber(
                user.contains(QStringLiteral("threshold")) ? user["threshold"] : QJsonValue(k.threshold), &t);
            item["threshold"] = whole && t >= k.min && t <= k.max ? t : static_cast<qint64>(k.threshold);
        }
        items[k.id] = item;
    }
    return {{"enabled", !(stored.contains(QStringLiteral("enabled")) && stored["enabled"].isBool() &&
                          !stored["enabled"].toBool())},
            {"items", items}};
}

// ---- showing an alert on the desktop

const int SHOW_MS = 15000; // how long a normal pop-up stays
const int RECENT_MAX = 30;
const double PENDING_MAX_AGE = 3600; // an alert that found no desktop is retried for an hour

// The notification tools to try, in order. Omarchy hides notifications in quiet mode, except critical ones from a
// sender named exactly "notify-send": a low battery must not be swallowed by that. (COOLPILOT_OMARCHY_SHELL replaces
// the folder that says it is Omarchy, for tests.)
QList<QStringList> commands(const QString &title, const QString &body, bool critical, bool bypassQuiet) {
    QString app = QStringLiteral("CoolPilot");
    const QByteArray omarchy = qgetenv("COOLPILOT_OMARCHY_SHELL");
    if (bypassQuiet && critical &&
        QFileInfo(omarchy.isNull() ? QStringLiteral("/usr/share/omarchy/shell") : QString::fromUtf8(omarchy)).isDir())
        app = QStringLiteral("notify-send");
    const QString urgency = critical ? QStringLiteral("critical") : QStringLiteral("normal");
    const QString timeout =
        critical ? QStringLiteral("0") : QString::number(SHOW_MS); // 0 = stays until dismissed (freedesktop spec)
    const QString level = critical ? QStringLiteral("2") : QStringLiteral("1");
    QList<QStringList> cmds;
    if (tools::onPath(QStringLiteral("notify-send")))
        cmds.append({"notify-send", "-a", app, "-i", "coolpilot", "-u", urgency, "-t", timeout, title, body});
    if (tools::onPath(QStringLiteral("gdbus")))
        cmds.append({"gdbus", "call", "--session", "--dest", "org.freedesktop.Notifications", "--object-path",
                     "/org/freedesktop/Notifications", "--method", "org.freedesktop.Notifications.Notify", app, "0",
                     "coolpilot", title, body, "[]", QStringLiteral("{'urgency': <byte %1>}").arg(level), timeout});
    if (tools::onPath(QStringLiteral("busctl")))
        cmds.append({"busctl", "--user", "call", "org.freedesktop.Notifications", "/org/freedesktop/Notifications",
                     "org.freedesktop.Notifications", "Notify", "susssasa{sv}i", app, "0", "coolpilot", title, body,
                     "0", "1", "urgency", "y", level, timeout});
    return cmds;
}

// Show one notification on one user's desktop: the tool that worked, or empty
QString sendOne(uint uid, const QString &rundir, const QString &title, const QString &body, bool critical,
                bool bypassQuiet) {
    for (const QStringList &cmd : commands(title, body, critical, bypassQuiet)) {
        const auto r = session::runAsUser(uid, rundir, cmd);
        if (r && r->exitCode == 0) return cmd.first();
    }
    return {};
}

QJsonObject deliver(const QString &title, const QString &body, bool critical = false, bool bypassQuiet = false) {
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

// ---- the recent list, and trying again for alerts nobody saw

QList<QJsonObject> &pending() {
    static QList<QJsonObject> p;
    return p;
}

void remember(const QJsonObject &alert) {
    QJsonArray recent{alert};
    for (const QJsonValue &v : config::get()["alerts_recent"].toArray())
        if (v.toObject()["id"].toString() != alert["id"].toString() && recent.size() < RECENT_MAX) recent.append(v);
    config::update({{"alerts_recent", recent}});
}

// Try the tools one after another on one desktop without holding the service up
void sendOneAsync(uint uid, const QString &rundir, QList<QStringList> cmds, std::function<void(QString tool)> done) {
    if (cmds.isEmpty()) {
        done({});
        return;
    }
    const QStringList cmd = cmds.takeFirst();
    session::runAsUserAsync(uid, rundir, cmd, 5000, [=](bool ok) {
        if (ok)
            done(cmd.first());
        else
            sendOneAsync(uid, rundir, cmds, done);
    });
}

// Every desktop in turn; `done(sent)` when the last one answered
void deliverAsync(QList<QPair<uint, QString>> sessionsLeft, QJsonObject alert, int sent,
                  std::function<void(int)> done) {
    if (sessionsLeft.isEmpty()) {
        done(sent);
        return;
    }
    const auto s = sessionsLeft.takeFirst();
    sendOneAsync(s.first, s.second,
                 commands(alert["title"].toString(), alert["body"].toString(), alert["critical"].toBool(),
                          alert["kind"].toString() == QLatin1String("battery_low")),
                 [=](QString tool) { deliverAsync(sessionsLeft, alert, sent + (tool.isEmpty() ? 0 : 1), done); });
}

void deliverLater(QJsonObject alert) {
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

void retryPending() {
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
void fire(const watch::Alert &a) {
    const QString id = QStringLiteral("%1-%2").arg(a.kind).arg(static_cast<qint64>(a.ts * 1000));
    const QJsonObject alert{{"id", id},
                            {"kind", a.kind},
                            {"ts", a.ts},
                            {"title", a.title},
                            {"body", a.body},
                            {"critical", a.critical},
                            {"sent", QJsonValue::Null}};
    remember(alert);
    deliverLater(alert);
}

} // namespace

bool isKind(const QString &kind) {
    for (const Kind &k : kinds())
        if (k.id == kind) return true;
    return false;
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
            if (!u["enabled"].isBool())
                throw Failure{QStringLiteral("%1: enabled must be true or false").arg(spec->label)};
            item["enabled"] = u["enabled"];
        }
        if (u.contains(QStringLiteral("threshold"))) {
            if (!spec->hasThreshold) throw Failure{QStringLiteral("%1 has no threshold").arg(spec->label)};
            qint64 t = 0;
            if (!py::wholeNumber(u["threshold"], &t) || t < spec->min || t > spec->max)
                throw Failure{QStringLiteral("%1: threshold must be %2-%3 %4")
                                  .arg(spec->label)
                                  .arg(spec->min)
                                  .arg(spec->max)
                                  .arg(spec->unit)};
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
        if (k.hasThreshold) {
            o["threshold"] = k.threshold;
            o["min"] = k.min;
            o["max"] = k.max;
            o["unit"] = k.unit;
        }
        json::merge(o, s["items"].toObject()[k.id].toObject());
        items.append(o);
    }
    QJsonArray tools;
    for (const char *t : {"notify-send", "gdbus", "busctl"})
        if (::tools::onPath(QLatin1String(t))) tools.append(QLatin1String(t));
    QJsonValue recent = config::get()["alerts_recent"];
    return {{"enabled", s["enabled"]},
            {"items", items},
            {"recent", recent.isArray() ? recent : QJsonValue(QJsonArray())},
            {"desktops", static_cast<int>(session::sessions().size())},
            {"tools", tools}};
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

QJsonObject test() {
    QJsonObject r = deliver(QStringLiteral("CoolPilot test alert"),
                            QStringLiteral("Desktop alerts work. You can change them on the Alerts page."));
    if (r["sent"].toInt() == 0)
        r["error"] = session::sessions().isEmpty() ? QStringLiteral("no logged-in desktop session found")
                                                   : QStringLiteral("no desktop session could show it");
    return r;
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
    static double lastRetry = 0; // a minute (COOLPILOT_ALERT_RETRY_SECONDS replaces it, for tests)
    static const double every = [] {
        bool ok = false;
        const double v = qEnvironmentVariable("COOLPILOT_ALERT_RETRY_SECONDS").toDouble(&ok);
        return ok ? qMax(0.05, v) : 60.0;
    }();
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

} // namespace alerts
