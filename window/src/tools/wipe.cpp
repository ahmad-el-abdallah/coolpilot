// Wipe files: the list a wipe works on, and the helper (coolpilot-wipe) that does it. Runs in the window, as the user.
//
// The work is done by the coolpilot-wipe helper (wipe/), which speaks JSON lines: one command per line in, one event
// per line out. It used to be started by the root service as the logged-in user; the window already is that user, so it
// starts the helper itself. The page can't name a path to wipe: it adds paths to a list, the helper reviews them (and
// says how sure a wipe could be), and a wipe works on that reviewed list.
#include "helperprocess.h"
#include "usertools.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QJsonArray>
#include <QObject>
#include <QUrl>
#include <QUrlQuery>

#include <algorithm>
#include <cmath>

namespace usertools::wipe {
namespace {

constexpr int MAX_PATHS = 500;

double now() { return double(QDateTime::currentMSecsSinceEpoch()) / 1000.0; }

// The list a wipe works on, as the helper reports it
class Service : public QObject {
public:
    Service() {
        reset();
        m_helper.environment = [] {
            const QString home = qEnvironmentVariable("COOLPILOT_WIPE_HOME");
            QProcessEnvironment env =
                HelperProcess::plainEnvironment(home.isEmpty() ? HelperProcess::userHome() : home);
            // Only for tests, which name the drives to look in so that they never read the real ones.
            if (qEnvironmentVariableIsSet("COOLPILOT_WIPE_TRASH_TOPS"))
                env.insert(QStringLiteral("COOLPILOT_WIPE_TRASH_TOPS"),
                           qEnvironmentVariable("COOLPILOT_WIPE_TRASH_TOPS"));
            return env;
        };
        m_helper.started = [this] {
            m_userName = HelperProcess::userName();
            reset();
        };
        m_helper.event = [this](const QJsonObject &ev) { onEvent(ev); };
        m_helper.stopped = [this] { onStopped(); };
    }

    // ---- the page's calls
    QJsonObject status() {
        QJsonArray itemsList;
        int scanning = 0;
        bool anyOpen = false;
        for (const QJsonObject &i : m_items) {
            itemsList << i;
            if (i.value(QStringLiteral("scanning")).toBool()) ++scanning;
            if (!i.value(QStringLiteral("blocked")).toBool()) anyOpen = true;
        }
        const bool ready = m_state == QLatin1String("review") && !m_items.isEmpty() && scanning == 0 && anyOpen;
        QJsonObject prog = m_progress;
        if (!prog.isEmpty()) {
            prog["speed"] = m_speed;
            const double end = m_state == QLatin1String("done") ? m_ended : now();
            prog["elapsed"] = std::max(0.0, end - m_started);
        }
        QJsonArray resultList;
        for (const QJsonObject &r : m_results) resultList << r;
        return {{"available", !m_helper.find().isEmpty()},
                {"user", m_userName},
                {"state", m_state},
                {"job", m_job},
                {"items", itemsList},
                {"scanning", scanning},
                {"ready", ready},
                {"notice", m_notice},
                {"progress", prog},
                {"stopping", m_stopping},
                {"results", resultList},
                {"space", m_space},
                {"error", m_error},
                {"find", m_find}};
    }
    bool busy() const { return m_state == QLatin1String("wiping"); }

    QJsonObject add(const QJsonValue &paths) {
        const QStringList clean = cleanPaths(paths);
        m_helper.start();
        if (m_state == QLatin1String("wiping")) throw Refusal{QStringLiteral("A wipe is running")};
        leaveFinishedList();
        QJsonArray list;
        for (const QString &p : clean) list << p;
        m_helper.send({{"cmd", "add"}, {"paths", list}});
        return {{"ok", true}};
    }

    QJsonObject remove(const QJsonValue &id) {
        if (!id.isDouble() || id.toDouble() != std::floor(id.toDouble()))
            throw Refusal{QStringLiteral("id must be a number")};
        if (m_state != QLatin1String("review")) throw Refusal{QStringLiteral("The list can't change now")};
        m_helper.send({{"cmd", "remove"}, {"id", id}});
        return {{"ok", true}};
    }

    QJsonObject clear() {
        if (m_state == QLatin1String("wiping")) throw Refusal{QStringLiteral("A wipe is running")};
        m_helper.send({{"cmd", "clear"}});
        return {{"ok", true}};
    }

    QJsonObject wipe(const QJsonValue &clearReadOnly) {
        if (!clearReadOnly.isBool()) throw Refusal{QStringLiteral("clear_read_only must be true or false")};
        if (m_state != QLatin1String("review") || !status().value(QStringLiteral("ready")).toBool())
            throw Refusal{QStringLiteral("The list isn't ready to wipe")};
        m_helper.send({{"cmd", "wipe"}, {"clearReadOnly", clearReadOnly}});
        return {{"ok", true}};
    }

    QJsonObject stop() {
        if (m_state != QLatin1String("wiping")) return {{"ok", true}};
        m_stopping = true;
        m_helper.send({{"cmd", "stop"}});
        return {{"ok", true}};
    }

    QJsonObject startSpace(const QJsonValue &folder) {
        if (!folder.isString() || !folder.toString().startsWith(QLatin1Char('/')))
            throw Refusal{QStringLiteral("folder must be one of the drives' folders")};
        if (m_state == QLatin1String("wiping")) throw Refusal{QStringLiteral("A wipe is running")};
        leaveFinishedList();
        m_helper.send({{"cmd", "space"}, {"folder", folder}});
        return {{"ok", true}};
    }

    // A read-only scan of a disk image (or a drive this user may read) for deleted files that may still be there. The
    // page learns the answer from status()["find"].
    QJsonObject findDeleted(const QJsonValue &path) {
        if (!validPath(path)) throw Refusal{QStringLiteral("path must be the full path of a disk image")};
        if (m_find.toObject().value(QStringLiteral("state")).toString() == QLatin1String("running"))
            throw Refusal{QStringLiteral("A scan is already running")};
        m_helper.send({{"cmd", "find"}, {"path", path}});
        return {{"ok", true}};
    }

    // What the helper answers to a question, later
    void ask(const QJsonObject &command, const HelperProcess::Answer &then) { m_helper.ask(command, then); }
    void shutdown() { m_helper.shutdown(); }

private:
    static bool validPath(const QJsonValue &p) {
        if (!p.isString()) return false;
        const QString s = p.toString();
        return s.startsWith(QLatin1Char('/')) && !s.contains(QChar(0)) && s.size() <= 4096;
    }

    static QStringList cleanPaths(const QJsonValue &paths) {
        if (!paths.isArray() || paths.toArray().isEmpty())
            throw Refusal{QStringLiteral("paths must be a list of file or folder paths")};
        if (paths.toArray().size() > MAX_PATHS)
            throw Refusal{QStringLiteral("at most %1 items at a time").arg(MAX_PATHS)};
        QStringList out;
        for (const QJsonValue &p : paths.toArray()) {
            if (!validPath(p)) throw Refusal{QStringLiteral("every path must be an absolute path")};
            out << p.toString();
        }
        return out;
    }

    void reset() {
        m_state = QStringLiteral("review"); // review | wiping | done
        m_job = QStringLiteral("files");    // files | space
        m_items.clear();
        m_results.clear();
        m_notice = QJsonValue(QJsonValue::Null);
        m_progress = {};
        m_stopping = false;
        m_space = QJsonValue(QJsonValue::Null);
        m_error = QJsonValue(QJsonValue::Null);
        m_speed = 0;
        m_speedT = 0;
        m_speedB = 0;
        m_started = 0;
        m_ended = 0;
    }

    void leaveFinishedList() {
        if (m_state != QLatin1String("done")) return;
        m_helper.send({{"cmd", "clear"}});
        reset();
    }

    void onEvent(const QJsonObject &ev) {
        const QString kind = ev.value(QStringLiteral("event")).toString();
        if (kind == QLatin1String("added")) {
            m_notice = QJsonValue(QJsonValue::Null);
            m_error = QJsonValue(QJsonValue::Null);
            m_items.append({{"id", ev["id"]}, {"path", ev["path"]}, {"scanning", true}});
        } else if (kind == QLatin1String("scanned")) {
            for (QJsonObject &i : m_items)
                if (i["id"] == ev["id"]) {
                    i = ev["item"].toObject();
                    i["scanning"] = false;
                }
        } else if (kind == QLatin1String("removed")) {
            m_items.erase(std::remove_if(m_items.begin(), m_items.end(),
                                         [&](const QJsonObject &i) { return i["id"] == ev["id"]; }),
                          m_items.end());
        } else if (kind == QLatin1String("cleared")) {
            reset();
        } else if (kind == QLatin1String("notice")) {
            m_notice = QJsonObject{{"kind", ev["kind"]}, {"path", ev["path"]}};
        } else if (kind == QLatin1String("state")) {
            if (ev["state"].toString() == QLatin1String("wiping")) {
                m_state = QStringLiteral("wiping");
                m_job = ev["job"].toString();
                m_progress = {};
                m_stopping = false;
                m_space = QJsonValue(QJsonValue::Null);
                m_error = QJsonValue(QJsonValue::Null);
                m_speed = 0;
                m_speedT = now();
                m_speedB = 0;
                m_started = now();
            }
        } else if (kind == QLatin1String("progress")) {
            const double t = now();
            const double done = ev["bytesDone"].toDouble();
            if (t - m_speedT >= 1.0) {
                const double latest = (done - m_speedB) / (t - m_speedT);
                m_speed = m_speed > 0 ? m_speed * 0.7 + latest * 0.3 : latest;
                m_speedT = t;
                m_speedB = done;
            }
            m_progress = {};
            for (const char *k : {"path", "bytesDone", "bytesTotal", "filesDone", "filesTotal"})
                m_progress[QLatin1String(k)] = ev[QLatin1String(k)];
        } else if (kind == QLatin1String("wiped")) {
            m_results.clear();
            for (const QJsonValue &r : ev["results"].toArray()) m_results.append(r.toObject());
            m_state = QStringLiteral("done");
            m_stopping = false;
            m_ended = now();
        } else if (kind == QLatin1String("spaceDone")) {
            m_space = ev;
            m_state = QStringLiteral("done");
            m_job = QStringLiteral("space");
            m_stopping = false;
            m_ended = now();
            m_progress["bytesDone"] = ev.contains(QStringLiteral("written")) ? ev["written"] : QJsonValue(0);
        } else if (kind == QLatin1String("finding")) {
            m_find = QJsonObject{{"state", "running"}, {"path", ev["path"]}};
        } else if (kind == QLatin1String("found")) {
            QJsonObject found = ev["result"].toObject();
            found["state"] = QStringLiteral("done");
            found["path"] = ev["path"];
            m_find = found;
        } else if (kind == QLatin1String("error") && !ev.contains(QStringLiteral("req"))) {
            m_error = ev["message"];
        }
        if (ev.contains(QStringLiteral("req")) && !ev["req"].isNull()) {
            const QString message = ev["message"].toString();
            if (kind != QLatin1String("error"))
                m_helper.answer(ev["req"].toInt(), ev, {});
            else
                m_helper.answer(ev["req"].toInt(), {},
                                message.isEmpty() ? QStringLiteral("the helper refused") : message);
        }
    }

    // The helper stopped (or was stopped): a wipe it didn't finish ends
    void onStopped() {
        if (m_find.toObject().value(QStringLiteral("state")).toString() == QLatin1String("running"))
            m_find =
                QJsonObject{{"state", "done"},       {"path", m_find.toObject()["path"]},
                            {"files", QJsonArray()}, {"total", 0},
                            {"truncated", false},    {"error", "The wipe helper stopped before the scan finished."}};
        if (m_state == QLatin1String("wiping")) {
            // The helper cleans up when asked to stop, but not when it is killed.
            m_state = QStringLiteral("done");
            m_stopping = false;
            m_error = QStringLiteral(
                "The wipe helper stopped before it finished. Check the leftover banner for a full drive.");
        }
    }

    HelperProcess m_helper{QStringLiteral("coolpilot-wipe"), QStringLiteral("wipe helper"), QStringLiteral("wipe"),
                           "COOLPILOT_WIPE_HELPER"};
    QString m_userName;

    QString m_state, m_job;
    QList<QJsonObject> m_items;
    QList<QJsonObject> m_results;
    QJsonValue m_notice, m_space, m_error;
    QJsonObject m_progress;
    bool m_stopping = false;
    double m_speed = 0, m_speedT = 0, m_speedB = 0, m_started = 0, m_ended = 0;
    QJsonValue m_find = QJsonValue(QJsonValue::Null); // the last "find deleted files" scan; kept across lists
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

} // namespace

bool busy() { return service().busy(); }

bool handle(const QString &method, const QStringList &seg, const QString &query, const QJsonValue &rawBody,
            const Done &done) {
    const QJsonObject body = rawBody.toObject();
    const int n = seg.size(); // "", "wipe-files", ...
    auto is = [&](const char *m) { return method == QLatin1String(m); };
    auto wrong = [&] {
        done(fail(QStringLiteral("method not allowed"), 405));
        return true;
    };
    // the helper's answer to a question, shaped by `shape`, or its refusal
    auto asked = [&](QJsonObject command, std::function<QJsonValue(const QJsonObject &)> shape) {
        service().ask(std::move(command), [done, shape](const QJsonObject &reply, const QString &failure) {
            if (!failure.isEmpty()) return done(fail(failure));
            try {
                done(ok(shape(reply)));
            } catch (const Refusal &e) {
                done(fail(e.message));
            }
        });
        return true;
    };
    try {
        if (n == 2) {
            if (!is("GET")) return wrong();
            done(ok(service().status()));
            return true;
        }
        const QString what = seg[2];
        const bool deeper = n == 4 && what == QLatin1String("leftovers") && seg[3] == QLatin1String("remove");
        if (n != 3 && !deeper) {
            done(fail(QStringLiteral("not found"), 404));
            return true;
        }
        auto post = [&](const char *name) { return what == QLatin1String(name); };
        if (deeper) {
            if (!is("POST")) return wrong();
            return asked({{"cmd", "removeLeftovers"}},
                         [](const QJsonObject &r) { return QJsonValue(QJsonObject{{"items", r["items"]}}); });
        }
        if (post("add")) {
            if (!is("POST")) return wrong();
            done(ok(service().add(body.value(QStringLiteral("paths")))));
            return true;
        }
        if (post("remove")) {
            if (!is("POST")) return wrong();
            done(ok(service().remove(body.value(QStringLiteral("id")))));
            return true;
        }
        if (post("clear")) {
            if (!is("POST")) return wrong();
            done(ok(service().clear()));
            return true;
        }
        if (post("wipe")) {
            if (!is("POST")) return wrong();
            done(ok(service().wipe(body.contains(QStringLiteral("clear_read_only"))
                                       ? body.value(QStringLiteral("clear_read_only"))
                                       : QJsonValue(false))));
            return true;
        }
        if (post("stop")) {
            if (!is("POST")) return wrong();
            done(ok(service().stop()));
            return true;
        }
        if (post("space")) {
            if (!is("POST")) return wrong();
            done(ok(service().startSpace(body.value(QStringLiteral("folder")))));
            return true;
        }
        if (post("find")) {
            if (!is("POST")) return wrong();
            done(ok(service().findDeleted(body.value(QStringLiteral("path")))));
            return true;
        }
        if (post("drives")) {
            if (!is("GET")) return wrong();
            return asked({{"cmd", "drives"}},
                         [](const QJsonObject &r) { return QJsonValue(QJsonObject{{"drives", r["drives"]}}); });
        }
        if (post("leftovers")) {
            if (!is("GET")) return wrong();
            return asked({{"cmd", "leftovers"}},
                         [](const QJsonObject &r) { return QJsonValue(QJsonObject{{"items", r["items"]}}); });
        }
        if (post("trash")) {
            if (!is("GET")) return wrong();
            // what is in the user's own trash folders; the helper looks, nothing here touches a file
            return asked({{"cmd", "trash"}}, [](const QJsonObject &r) {
                return QJsonValue(
                    QJsonObject{{"items", r.contains(QStringLiteral("items")) ? r["items"] : QJsonValue(QJsonArray())},
                                {"truncated", r["truncated"].toBool()}});
            });
        }
        if (post("browse")) {
            if (!is("GET")) return wrong();
            QString path;
            for (const QString &pair : query.split(QLatin1Char('&'), Qt::SkipEmptyParts))
                if (pair.section(QLatin1Char('='), 0, 0) == QLatin1String("path")) {
                    path = QUrl::fromPercentEncoding(
                        pair.section(QLatin1Char('='), 1).replace(QLatin1Char('+'), QLatin1Char(' ')).toUtf8());
                    break;
                }
            if (path.contains(QChar(0)) || path.size() > 4096 ||
                (!path.isEmpty() && !path.startsWith(QLatin1Char('/'))))
                throw Refusal{QStringLiteral("path must be an absolute path")};
            return asked({{"cmd", "browse"}, {"path", path}}, [](const QJsonObject &r) {
                if (!r["error"].toString().isEmpty()) throw Refusal{r["error"].toString()};
                QJsonObject out = r;
                out.remove(QStringLiteral("event"));
                out.remove(QStringLiteral("req"));
                return QJsonValue(out);
            });
        }
        done(fail(QStringLiteral("not found"), 404));
        return true;
    } catch (const Refusal &e) {
        done(fail(e.message));
        return true;
    }
}

} // namespace usertools::wipe
