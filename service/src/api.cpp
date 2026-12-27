#include "api.h"

#include "base/config.h"
#include "base/failure.h"
#include "base/jsonutil.h"
#include "base/pyformat.h"
#include "base/timestamp.h"
#include "desktop/alerts.h"
#include "desktop/gpumode.h"
#include "desktop/nightlight.h"
#include "desktop/pointer.h"
#include "desktop/workspaces.h"
#include "displays/monitors.h"
#include "docker/docker.h"
#include "hardware/fans.h"
#include "hardware/keyboard.h"
#include "hardware/sensors.h"
#include "hardware/settings.h"
#include "processes.h"
#include "records/blackbox.h"
#include "records/crashdiag.h"
#include "records/report.h"
#include "system.h"
#include "tuning/backup.h"
#include "tuning/chargelimit.h"
#include "tuning/fanmode.h"
#include "tuning/profiles.h"
#include "tuning/stability.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>
#include <QUrl>
#include <QUrlQuery>

#include <algorithm>

namespace {

Reply ok(const QJsonValue &body) { return {200, body}; }
Reply error(const QString &message, int status = 400) { return {status, QJsonObject{{"error", message}}}; }

struct BadRequest {
    QString message;
};

// The request's JSON object, {} when there is none. Anything else is the caller's mistake.
QJsonObject objectBody(const QJsonValue &body) {
    if (body.isNull() || body.isUndefined()) return {};
    if (!body.isObject()) throw BadRequest{QStringLiteral("the request must be a JSON object")};
    return body.toObject();
}

// body[name], or `fallback` when the key isn't there (a null that is there stays a null)
QJsonValue field(const QJsonObject &body, const char *name, const QJsonValue &fallback) {
    const QString key = QLatin1String(name);
    return body.contains(key) ? body[key] : fallback;
}
QString textField(const QJsonObject &body, const char *name) { return py::str(field(body, name, QString())); }
bool flagField(const QJsonObject &body, const char *name, bool fallback) {
    return py::truthy(field(body, name, fallback));
}

QJsonObject objectField(const QJsonObject &body, const QString &name) {
    const QJsonValue v = body[name];
    if (v.isNull() || v.isUndefined()) return {};
    if (!v.isObject()) throw BadRequest{name + QStringLiteral(" must be a JSON object")};
    return v.toObject();
}

// A session is named by the kernel's boot id, without its dashes
bool isBootId(const QString &s) {
    static const QRegularExpression bootId(QStringLiteral("^[0-9a-f]{32}$"));
    return bootId.match(s).hasMatch();
}

Reply changeSetting(const QString &key, const QJsonObject &body) {
    if (!body.contains(QStringLiteral("value"))) return error(QStringLiteral("missing 'value'"));
    const QJsonValue value = body[QStringLiteral("value")];
    QJsonObject res;
    if (key == QLatin1String("platform_profile")) {
        const Setting *s = settings::find(key);
        profiles::setPlatformProfile(s->validate(value).toString());
        fanMode::enforce(); // the firmware just reloaded its own fan curves
        res = s->describe();
    } else {
        if (key == QLatin1String("charge_limit") && chargeLimit::fullOnceActive())
            chargeLimit::stopFullOnce(QStringLiteral("manual"), false); // a hand-picked limit ends "100% once"
        res = settings::set(key, value);
        if (key == QLatin1String("charge_limit"))
            config::update({{"charge_limit_boot", res["value"]}}); // sticks, like the Fans page mode
    }
    config::update({{"active_profile", QJsonValue::Null}});
    return ok(res);
}

QJsonObject fansAnswer() { return json::merged(fans::readAll(), fanMode::state()); }

QJsonObject profilesAnswer() {
    QJsonObject cfg = config::get();
    cfg["stability_on"] = stability::isOn();
    return {{"profiles", profiles::list()}, {"config", cfg}};
}

Reply editFanCurve(int fan, const QJsonObject &body) {
    if (py::truthy(body["reset"]))
        fans::reset(fan);
    else if (body.contains(QStringLiteral("points")))
        fans::setCurve(fan, body["points"], flagField(body, "custom", true));
    else if (body.contains(QStringLiteral("custom")))
        fans::setMode(fan, py::truthy(body["custom"]));
    else
        return error(QStringLiteral("nothing to do"));
    fanMode::rememberCustom(); // hand edits become the "custom" fan mode and stick
    return ok(fansAnswer());
}

Reply setKeyboard(const QJsonObject &body) {
    QJsonArray rgb{255, 255, 255};
    if (body.contains(QStringLiteral("rgb"))) {
        if (!body["rgb"].isArray()) return error(QStringLiteral("rgb must be three integers 0-255"));
        rgb = QJsonArray();
        for (const QJsonValue &c : body["rgb"].toArray()) {
            qint64 n = 0;
            if (c.isString()) {
                bool good = false;
                n = c.toString().trimmed().toLongLong(&good);
                if (!good)
                    return error(
                        QStringLiteral("invalid literal for int() with base 10: %1").arg(py::repr(c.toString())));
            } else if (c.isDouble())
                n = static_cast<qint64>(c.toDouble());
            else if (c.isBool())
                n = c.toBool() ? 1 : 0;
            else
                return error(
                    QStringLiteral("int() argument must be a string, a bytes-like object or a real number, not '%1'")
                        .arg(c.isNull() ? QStringLiteral("NoneType") : QStringLiteral("list")));
            rgb.append(n);
        }
    }
    QJsonValue speed = field(body, "speed", 0);
    if (speed.isString()) {
        bool good = false;
        const qint64 n = speed.toString().trimmed().toLongLong(&good);
        if (!good)
            return error(QStringLiteral("invalid literal for int() with base 10: %1").arg(py::repr(speed.toString())));
        speed = n;
    } else if (speed.isBool())
        speed = speed.toBool() ? 1 : 0;
    else if (speed.isDouble())
        speed = static_cast<qint64>(speed.toDouble());
    else
        return error(
            QStringLiteral("int() argument must be a string, a bytes-like object or a real number, not 'NoneType'"));
    keyboard::set(py::str(body["mode"]), rgb, speed);
    return ok(keyboard::state());
}

// "/api/profiles/Caf%C3%A9/apply" -> "", "api", "profiles", "Café", "apply": the path split at "/" first, then each
// piece read as a URL does. A piece that reads as a "/" (%2F) or a NUL gives no pieces at all: no piece may ever reach
// a file name as a path.
QStringList splitPath(const QString &path) {
    QStringList seg = path.split(QLatin1Char('/'));
    for (QString &s : seg) {
        if (!s.contains(QLatin1Char('%'))) continue;
        s = QUrl::fromPercentEncoding(s.toUtf8());
        if (s.contains(QLatin1Char('/')) || s.contains(QChar(0))) return {};
    }
    return seg;
}

struct Request {
    QString method;
    QStringList seg; // the path's pieces: "", "api", the area, ...
    QUrlQuery query;
    QJsonValue rawBody;

    bool is(const char *m) const { return method == QLatin1String(m); }
    bool isArea() const { return seg.size() == 3; } // /api/<area>
    bool isSub(const char *name) const {
        return seg.size() == 4 && seg[3] == QLatin1String(name);
    } // /api/<area>/<name>
    bool isNamed() const { return seg.size() == 4 && !seg[3].isEmpty(); } // /api/<area>/<anything>
    bool isAction(const char *name) const {
        return seg.size() == 5 && seg[4] == QLatin1String(name);
    } // /api/<area>/<anything>/<name>
    QString queryText(const char *name) const { return query.queryItemValue(QLatin1String(name), QUrl::FullyDecoded); }
    QJsonObject body() const { return objectBody(rawBody); } // throws BadRequest
};

Reply notFound() { return error(QStringLiteral("not found"), 404); }
Reply wrongMethod() { return error(QStringLiteral("method not allowed"), 405); }

// One function per area, /api/<area>/... . Which paths exist is looked at before the method: an unknown path is a 404,
// a known one with the wrong method a 405.

Reply sensorCalls(const Request &r) {
    if (!r.isArea()) return notFound();
    return r.is("GET") ? ok(sensors::snapshot()) : wrongMethod();
}

Reply settingCalls(const Request &r) {
    if (r.isArea()) return r.is("GET") ? ok(settings::describeAll()) : wrongMethod();
    if (r.isNamed()) return r.is("POST") ? changeSetting(r.seg[3], r.body()) : wrongMethod();
    return notFound();
}

Reply fanCalls(const Request &r) {
    if (r.isArea()) return r.is("GET") ? ok(fansAnswer()) : wrongMethod();
    if (r.isSub("mode")) {
        if (!r.is("POST")) return wrongMethod();
        const QJsonObject results = fanMode::setMode(py::str(r.body()["mode"]));
        return ok(json::merged(fansAnswer(), {{"results", results}}));
    }
    if (r.isNamed()) {
        bool isNumber = false;
        const int fan = r.seg[3].toInt(&isNumber);
        if (!isNumber || !r.seg[3].at(0).isDigit()) return notFound();
        return r.is("POST") ? editFanCurve(fan, r.body()) : wrongMethod();
    }
    return notFound();
}

Reply keyboardCalls(const Request &r) {
    if (!r.isArea()) return notFound();
    if (r.is("GET")) return ok(keyboard::state());
    return r.is("POST") ? setKeyboard(r.body()) : wrongMethod();
}

Reply profileCalls(const Request &r) {
    if (r.isArea()) {
        if (r.is("GET")) return ok(profilesAnswer());
        if (!r.is("POST")) return wrongMethod();
        const QJsonObject body = r.body();
        profiles::saveCurrent(textField(body, "name"), textField(body, "description"),
                              flagField(body, "include_fans", true));
        return ok(profilesAnswer());
    }
    if (r.isNamed()) {
        if (!r.is("DELETE")) return wrongMethod();
        profiles::remove(r.seg[3]);
        return ok(profilesAnswer());
    }
    if (!r.isAction("apply") && !r.isAction("boot")) return notFound();
    if (!r.is("POST")) return wrongMethod();
    const QJsonObject body = r.body();
    try {
        if (r.isAction("apply")) return ok(QJsonObject{{"results", profiles::apply(r.seg[3])}});
        profiles::setBoot(flagField(body, "enabled", true) ? std::optional<QString>(r.seg[3]) : std::nullopt);
    } catch (const Failure &e) { // no such profile
        return error(e.message, 404);
    }
    return ok(profilesAnswer());
}

Reply resetCalls(const Request &r) {
    if (!r.isArea()) return notFound();
    if (!r.is("POST")) return wrongMethod();
    return ok(QJsonObject{{"results", profiles::factoryReset(py::truthy(r.body()["delete_profiles"]))}});
}

Reply stabilityCalls(const Request &r) {
    if (r.isArea()) {
        if (r.is("GET")) return ok(stability::state());
        if (!r.is("POST")) return wrongMethod();
        const bool on = py::truthy(r.body()["enabled"]);
        const QJsonObject results = on ? stability::turnOn() : stability::turnOff();
        return ok(QJsonObject{{"results", results}, {"config", config::get()}, {"state", stability::state()}});
    }
    if (r.seg.size() != 4 || !r.is("POST")) return notFound();
    const QJsonObject body = r.body();
    QJsonObject results;
    if (r.isSub("config")) {
        results =
            stability::update(objectField(body, QStringLiteral("items")), objectField(body, QStringLiteral("fans")));
    } else if (r.isSub("reset")) {
        const QJsonValue key = body["key"];
        if (!key.isNull() && !key.isUndefined() && !key.isString()) return error(QStringLiteral("key must be text"));
        results = stability::reset(key.isString() ? std::optional<QString>(key.toString()) : std::nullopt);
    } else if (r.isSub("section")) {
        results = stability::setSection(py::str(body["section"]), py::str(body["mode"]));
    } else if (r.isSub("boot")) {
        stability::setBoot(py::truthy(body["enabled"]));
        return ok(stability::state());
    } else {
        return notFound();
    }
    return ok(QJsonObject{{"results", results}, {"state", stability::state()}});
}

// Charging to 100% once
Reply batteryCalls(const Request &r) {
    if (!r.isSub("full-once")) return notFound();
    if (r.is("GET")) return ok(chargeLimit::fullOnceState());
    if (!r.is("POST")) return wrongMethod();
    return ok(flagField(r.body(), "enabled", true) ? chargeLimit::startFullOnce()
                                                   : chargeLimit::stopFullOnce(QStringLiteral("cancelled")));
}

Reply backupCalls(const Request &r) {
    if (r.isArea()) return r.is("GET") ? ok(backup::exportAll()) : wrongMethod();
    if (r.isSub("inspect")) return r.is("POST") ? ok(backup::inspect(r.body()["data"])) : wrongMethod();
    if (r.isSub("restore")) {
        if (!r.is("POST")) return wrongMethod();
        const QJsonObject body = r.body();
        const QJsonValue parts = field(body, "parts", QJsonArray{"profiles", "stability", "preferences"});
        if (!parts.isArray()) return error(QStringLiteral("parts must be a list"));
        return ok(backup::restore(body["data"], parts.toArray()));
    }
    return notFound();
}

Reply systemCalls(const Request &r) {
    if (r.isArea()) return r.is("GET") ? ok(systemInfo::info()) : wrongMethod();
    if (r.isSub("warranty")) return r.is("POST") ? ok(systemInfo::setWarranty(r.body())) : wrongMethod();
    return notFound();
}

Reply statusCalls(const Request &r) {
    if (!r.isArea()) return notFound();
    return r.is("GET") ? ok(systemInfo::status(!r.queryText("crash").isEmpty())) : wrongMethod();
}

Reply reportCalls(const Request &r) {
    if (r.isArea()) {
        if (!r.is("GET")) return wrongMethod();
        qint64 days = 30;
        QString why;
        if (r.query.hasQueryItem(QStringLiteral("days")) && !py::intFromText(r.queryText("days"), &days, &why))
            return error(why);
        return ok(repairReport::build(static_cast<int>(std::clamp<qint64>(days, -1, 100000))));
    }
    if (r.isSub("exclude")) {
        if (!r.is("POST")) return wrongMethod();
        const QJsonObject body = r.body();
        const QString boot = textField(body, "boot");
        if (!isBootId(boot)) return error(QStringLiteral("bad session id"));
        return ok(QJsonObject{{"excluded", repairReport::setExcluded(boot, flagField(body, "excluded", true))}});
    }
    if (r.isSub("symptoms"))
        return r.is("POST") ? ok(repairReport::saveSymptoms(textField(r.body(), "symptoms"))) : wrongMethod();
    return notFound();
}

Reply crashTestCalls(const Request &r) {
    if (r.isArea()) return r.is("GET") ? ok(crashdiag::status()) : wrongMethod();
    if (r.isSub("start")) {
        if (!r.is("POST")) return wrongMethod();
        const QJsonObject body = r.body();
        qint64 minutes = 10;
        QString why;
        if (body.contains(QStringLiteral("minutes")) && !py::intFromValue(body["minutes"], &minutes, &why))
            return error(why);
        return ok(crashdiag::start(py::str(body["test"]), minutes));
    }
    if (r.isSub("stop")) return r.is("POST") ? ok(crashdiag::stop()) : wrongMethod();
    if (r.isSub("mark")) return r.is("POST") ? ok(crashdiag::mark(py::str(r.body()["area"]))) : wrongMethod();
    if (r.isSub("logs"))
        return r.is("GET") ? ok(QJsonObject{{"logs", crashdiag::logs()}, {"results", crashdiag::results()}})
                           : wrongMethod();
    if (r.seg.size() == 5 && r.seg[3] == QLatin1String("logs")) {
        if (!r.is("GET")) return wrongMethod();
        try {
            return ok(crashdiag::readLog(r.seg[4]));
        } catch (const Failure &e) {
            return error(e.message, 404);
        }
    }
    if (r.isSub("report")) return r.is("GET") ? ok(QJsonObject{{"report", crashdiag::report()}}) : wrongMethod();
    if (r.isSub("crashes"))
        return r.is("GET") ? ok(QJsonObject{{"boots", crashdiag::crashHistory()}, {"now", timestamp::now()}})
                           : wrongMethod();
    return notFound();
}

Reply processCalls(const Request &r) {
    if (r.isArea()) {
        if (!r.is("GET")) return wrongMethod();
        qint64 limit = 50;
        if (r.query.hasQueryItem(QStringLiteral("limit"))) {
            bool good = false;
            limit = r.queryText("limit").trimmed().toLongLong(&good);
            if (!good) return error(QStringLiteral("limit must be a whole number"));
            if (limit < 0) return error(QStringLiteral("limit must be 0 or more"));
        }
        return ok(processes::list(static_cast<int>(std::min<qint64>(limit, 1000000))));
    }
    if (r.isSub("clean"))
        return r.is("POST") ? ok(processes::dropCaches(flagField(r.body(), "compact", false))) : wrongMethod();
    return notFound();
}

Reply blackBoxCalls(const Request &r) {
    if (r.isArea()) {
        if (r.is("GET")) return ok(blackbox::status());
        if (!r.is("POST")) return wrongMethod();
        config::update({{"blackbox", py::truthy(r.body()["enabled"])}});
        return ok(blackbox::status());
    }
    if (r.isSub("crashes"))
        return r.is("GET") ? ok(QJsonObject{{"crashes", blackbox::crashEvents()},
                                            {"seen", json::orNull(config::get()["crash_seen"])}})
                           : wrongMethod();
    if (r.seg.size() == 5 && r.seg[3] == QLatin1String("crashes")) {
        if (!r.is("GET")) return wrongMethod();
        const auto detail = isBootId(r.seg[4]) ? blackbox::crashDetail(r.seg[4]) : std::nullopt;
        return detail ? ok(*detail) : error(QStringLiteral("no recording for that session"), 404);
    }
    if (r.isSub("seen")) {
        if (!r.is("POST")) return wrongMethod();
        const QString boot = textField(r.body(), "boot");
        if (!isBootId(boot)) return error(QStringLiteral("bad session id"));
        config::update({{"crash_seen", boot}});
        return ok(QJsonObject{{"seen", boot}});
    }
    return notFound();
}

Reply historyCalls(const Request &r) {
    if (!r.isArea()) return notFound();
    if (!r.is("GET")) return wrongMethod();
    return ok(blackbox::history(r.query.hasQueryItem(QStringLiteral("range")) ? r.queryText("range")
                                                                              : QStringLiteral("24h")));
}

Reply nightLightCalls(const Request &r) {
    if (!r.isArea()) return notFound();
    if (r.is("GET")) return ok(nightLight::describe());
    if (!r.is("POST")) return wrongMethod();
    const QJsonObject body = r.body();
    return ok(nightLight::setMode(py::str(body["mode"]), body));
}

Reply pointerCalls(const Request &r) {
    if (r.isArea()) return r.is("GET") ? ok(pointer::describe()) : wrongMethod();
    if (r.isSub("input-lua")) {
        if (r.is("GET")) return ok(pointer::inputLua());
        return r.is("POST") ? ok(pointer::setInputLua(field(r.body(), "content", QString()))) : wrongMethod();
    }
    if (r.isNamed()) {
        if (!r.is("POST")) return wrongMethod();
        const QJsonObject body = r.body();
        if (!body.contains(QStringLiteral("value"))) return error(QStringLiteral("missing 'value'"));
        double v = 0;
        QString why;
        if (!py::floatFromValue(body["value"], &v, &why)) return error(why);
        return ok(pointer::set(r.seg[3], v));
    }
    return notFound();
}

// Which GPU draws the desktop
Reply gpuCalls(const Request &r) {
    if (r.isSub("desktop-mode")) {
        if (r.is("GET")) return ok(gpuMode::describe());
        return r.is("POST") ? ok(gpuMode::setMode(textField(r.body(), "mode").trimmed())) : wrongMethod();
    }
    if (r.isAction("restart") && r.seg[3] == QLatin1String("desktop-mode"))
        return r.is("POST") ? ok(gpuMode::restartSession()) : wrongMethod();
    return notFound();
}

Reply monitorCalls(const Request &r) {
    if (r.isArea()) return r.is("GET") ? ok(monitors::describe()) : wrongMethod();
    static const QStringList actions{QStringLiteral("arrange"), QStringLiteral("project"), QStringLiteral("keep"),
                                     QStringLiteral("revert"), QStringLiteral("identify")};
    if (r.seg.size() != 4 || !actions.contains(r.seg[3])) return notFound();
    if (!r.is("POST")) return wrongMethod();
    if (r.isSub("arrange")) {
        const QJsonObject body = r.body();
        return ok(monitors::arrange(field(body, "monitors", QJsonArray()), py::truthy(body["confirm"])));
    }
    if (r.isSub("project")) {
        const QJsonObject body = r.body();
        return ok(monitors::project(textField(body, "mode"), body["name"], py::truthy(body["confirm"])));
    }
    if (r.isSub("keep")) return ok(monitors::keep());
    if (r.isSub("revert")) return ok(monitors::revert());
    return error(QStringLiteral("the numbers on the displays are not available yet"));
}

Reply workspaceCalls(const Request &r) {
    if (r.isArea()) return r.is("GET") ? ok(workspaces::describe()) : wrongMethod();
    if (!r.isSub("switch") && !r.isSub("move")) return notFound();
    if (!r.is("POST")) return wrongMethod();
    const QJsonObject body = r.body();
    if (!body.contains(QStringLiteral("workspace"))) return error(QStringLiteral("'workspace'"));
    qint64 n = 0;
    QString why;
    if (!py::intFromValue(body["workspace"], &n, &why)) return error(why);
    return ok(r.isSub("move") ? workspaces::move(textField(body, "address"), n, flagField(body, "follow", false))
                              : workspaces::switchTo(n));
}

Reply alertCalls(const Request &r) {
    if (r.isArea()) {
        if (r.is("GET")) return ok(alerts::state());
        if (!r.is("POST")) return wrongMethod();
        const QJsonObject body = r.body();
        objectField(body, QStringLiteral("items"));
        return ok(alerts::update(body));
    }
    if (r.isSub("test")) return r.is("POST") ? ok(alerts::test()) : wrongMethod();
    if (r.isSub("recent")) {
        if (!r.is("DELETE")) return wrongMethod();
        alerts::clearRecent();
        return ok(alerts::state());
    }
    return notFound();
}

using Calls = Reply (*)(const Request &);
const QHash<QString, Calls> &areas() {
    static const QHash<QString, Calls> a{{"sensors", sensorCalls},
                                         {"settings", settingCalls},
                                         {"fans", fanCalls},
                                         {"keyboard", keyboardCalls},
                                         {"profiles", profileCalls},
                                         {"reset", resetCalls},
                                         {"stability", stabilityCalls},
                                         {"battery", batteryCalls},
                                         {"backup", backupCalls},
                                         {"system", systemCalls},
                                         {"status", statusCalls},
                                         {"report", reportCalls},
                                         {"diag", crashTestCalls},
                                         {"processes", processCalls},
                                         {"blackbox", blackBoxCalls},
                                         {"history", historyCalls},
                                         {"nightlight", nightLightCalls},
                                         {"pointer", pointerCalls},
                                         {"gpu", gpuCalls},
                                         {"monitors", monitorCalls},
                                         {"workspaces", workspaceCalls},
                                         {"alerts", alertCalls}};
    return a;
}

bool isApiPath(const QStringList &seg) { return seg.size() >= 3 && seg[0].isEmpty() && seg[1] == QLatin1String("api"); }

} // namespace

namespace api {

Reply handle(const QString &method, const QString &pathAndQuery, const QJsonValue &rawBody) {
    const Request r{method, splitPath(pathAndQuery.section(QLatin1Char('?'), 0, 0)),
                    QUrlQuery(pathAndQuery.section(QLatin1Char('?'), 1)), rawBody};
    if (!isApiPath(r.seg)) return notFound();
    const Calls calls = areas().value(r.seg[2]);
    if (!calls) return notFound();
    config::takeFailure(); // one from a timer or an earlier call isn't this call's
    try {
        const Reply reply = calls(r);
        const QString unsaved = config::takeFailure();
        // a page that only reads must keep working when the disk is full
        if (unsaved.isEmpty() || method == QLatin1String("GET") || reply.status >= 400) return reply;
        return error(QStringLiteral("this couldn't be saved, so it won't last - %1").arg(unsaved), 500);
    } catch (const Failure &e) {
        return error(e.message);
    } catch (const BadRequest &e) {
        return error(e.message);
    } catch (const SettingError &e) {
        return error(e.message);
    } catch (const HardwareError &e) {
        return error(e.message);
    }
}

void handleAsync(const QString &method, const QString &pathAndQuery, const QJsonValue &body, Done done) {
    const QStringList seg = splitPath(pathAndQuery.section(QLatin1Char('?'), 0, 0));
    if (isApiPath(seg) && seg.size() >= 4 && seg[2] == QLatin1String("docker"))
        return docker::handle(method, seg, QUrlQuery(pathAndQuery.section(QLatin1Char('?'), 1)), body, std::move(done));
    done(handle(method, pathAndQuery, body));
}

} // namespace api
