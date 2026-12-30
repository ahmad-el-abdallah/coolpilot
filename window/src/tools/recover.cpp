// Recover: finding deleted files on a drive and copying them to another one. Runs in the window, as the user.
//
// All of the work is done by the coolpilot-recover helper (recover/), which never writes to the drive it reads. This
// only passes on what the page asks, and remembers the last state the helper told, so that the page's polls cost
// nothing.
#include "helperprocess.h"
#include "usertools.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QUrlQuery>

namespace usertools::recover {
namespace {

QJsonObject nothingOpen() {
    return {{"state", "idle"},
            {"drive", QJsonObject()},
            {"copy", ""},
            {"volumes", QJsonArray()},
            {"notes", QJsonArray()},
            {"counts", QJsonObject{{"total", 0}, {"kinds", QJsonObject()}, {"states", QJsonObject()}}},
            {"scanned", ""},
            {"badReads", 0},
            {"stopping", false},
            {"error", ""},
            {"restored", QJsonObject()}};
}

class Service : public QObject {
public:
    Service() {
        m_helper.environment = [] {
            QProcessEnvironment env = HelperProcess::plainEnvironment(HelperProcess::userHome());
            // Some distributions keep PhotoRec with the administrator's programs. It runs as the user all the same.
            env.insert(QStringLiteral("PATH"), env.value(QStringLiteral("PATH")) + QStringLiteral(":/usr/sbin:/sbin"));
            for (const char *name : {"XDG_CACHE_HOME", "DBUS_SYSTEM_BUS_ADDRESS"}) // the second is for tests
                if (qEnvironmentVariableIsSet(name)) env.insert(QString::fromLatin1(name), qEnvironmentVariable(name));
            return env;
        };
        m_helper.started = [this] { m_status = nothingOpen(); };
        m_helper.stopped = [this] {
            const bool open = m_status["state"].toString() != QLatin1String("idle");
            m_status = nothingOpen();
            if (open) m_status["error"] = "The recovery helper stopped, so the drive was closed. Open it again.";
        };
        m_helper.event = [this](const QJsonObject &ev) {
            if (ev["event"].toString() == QLatin1String("status")) {
                m_status = ev;
                m_status.remove(QStringLiteral("event"));
            } else {
                m_helper.answer(ev["req"].toInt(), ev, ev["error"].toString());
            }
        };
    }
    QJsonObject status() const {
        QJsonObject s = m_status;
        s["available"] = !m_helper.find().isEmpty();
        return s;
    }
    // Not while it waits for the password: nothing is lost then, and the wait can't be cut short.
    bool busy() const { return !QStringList{"idle", "opening", "open"}.contains(m_status["state"].toString()); }
    void ask(const QJsonObject &command, const HelperProcess::Answer &then) { m_helper.ask(command, then); }
    void shutdown() { m_helper.shutdown(); }

private:
    HelperProcess m_helper{QStringLiteral("coolpilot-recover"), QStringLiteral("recovery helper"),
                           QStringLiteral("recover"), "COOLPILOT_RECOVER_HELPER"};
    QJsonObject m_status = nothingOpen();
};

Service &service() {
    static Service *s = [] {
        auto *created = new Service;
        QObject::connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, created,
                         [created] { created->shutdown(); });
        return created;
    }();
    return *s;
}

QString fullPath(const QJsonValue &v, const char *what) {
    const QString p = v.toString();
    if (!p.startsWith(QLatin1Char('/')) || p.contains(QChar(0)) || p.size() > 4096)
        throw Refusal{QStringLiteral("%1 must be a full path").arg(QLatin1String(what))};
    return p;
}

// The helper's command for what the page asks, or an empty one when there is no such thing
QJsonObject commandFor(const QString &method, const QString &what, const QString &query, const QJsonObject &body) {
    if (method == QLatin1String("GET")) {
        if (what == QLatin1String("drives") || what == QLatin1String("places")) return {{"cmd", what}};
        if (what != QLatin1String("results")) return {};
        const QUrlQuery q(query);
        const auto word = [&](const char *name) { return q.queryItemValue(QLatin1String(name), QUrl::FullyDecoded); };
        return {{"cmd", what},
                {"text", word("text")},
                {"kind", word("kind")},
                {"state", word("state")},
                {"sort", word("sort")},
                {"from", word("from").toInt()},
                {"count", word("count").toInt()}};
    }
    if (what == QLatin1String("stop") || what == QLatin1String("close")) return {{"cmd", what}};
    if (what == QLatin1String("open")) {
        if (body.contains(QStringLiteral("image"))) return {{"cmd", what}, {"image", fullPath(body["image"], "image")}};
        if (body["drive"].toString().isEmpty()) throw Refusal{QStringLiteral("drive or image is needed")};
        return {{"cmd", what}, {"drive", body["drive"]}};
    }
    if (what == QLatin1String("copy")) return {{"cmd", what}, {"folder", fullPath(body["folder"], "folder")}};
    if (what == QLatin1String("scan")) {
        if (!body["deep"].isBool()) throw Refusal{QStringLiteral("deep must be true or false")};
        return {{"cmd", what}, {"deep", body["deep"]}};
    }
    if (what == QLatin1String("restore")) {
        QJsonObject c{{"cmd", what}, {"folder", fullPath(body["folder"], "folder")}};
        if (body["ids"].isArray()) {
            c["ids"] = body["ids"];
            return c;
        }
        // Everything a filter shows: which files that are has to be said, not left out.
        if (!body["state"].isString()) throw Refusal{QStringLiteral("ids or state is needed")};
        for (const char *name : {"text", "kind", "state"})
            c[QLatin1String(name)] = body[QLatin1String(name)].toString();
        return c;
    }
    return {};
}

bool known(const QString &what) {
    return QStringList{"drives", "places", "results", "open", "copy", "scan", "restore", "stop", "close"}.contains(
        what);
}

} // namespace

bool busy() { return service().busy(); }

bool handle(const QString &method, const QStringList &seg, const QString &query, const QJsonValue &body,
            const Done &done) {
    if (seg.size() == 2 && method == QLatin1String("GET")) {
        done(ok(service().status()));
        return true;
    }
    if (seg.size() != 2 && (seg.size() != 3 || !known(seg[2]))) {
        done(fail(QStringLiteral("not found"), 404));
        return true;
    }
    try {
        const QJsonObject command = commandFor(method, seg.value(2), query, body.toObject());
        if (command.isEmpty() || (method != QLatin1String("GET") && method != QLatin1String("POST"))) {
            done(fail(QStringLiteral("method not allowed"), 405));
            return true;
        }
        service().ask(command, [done](QJsonObject reply, const QString &error) {
            if (!error.isEmpty()) return done(fail(error));
            reply.remove(QStringLiteral("event"));
            reply.remove(QStringLiteral("req"));
            done(ok(reply));
        });
    } catch (const Refusal &e) {
        done(fail(e.message));
    }
    return true;
}

} // namespace usertools::recover
