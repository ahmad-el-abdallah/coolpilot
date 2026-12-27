#include "api.h"

#include "processes.h"
#include "system.h"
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
#include "records/blackbox.h"
#include "records/crashdiag.h"
#include "records/report.h"
#include "tuning/backup.h"
#include "tuning/chargelimit.h"
#include "tuning/fanmode.h"
#include "tuning/profiles.h"
#include "tuning/stability.h"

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

Reply changeSetting(const QString &key, const QJsonObject &body) {
    if (!body.contains(QStringLiteral("value"))) return error(QStringLiteral("missing 'value'"));
    const QJsonValue value = body[QStringLiteral("value")];
    QJsonObject res;
    if (key == QLatin1String("platform_profile")) {
        const Setting *s = settings::find(key);
        profiles::setPlatformProfile(s->validate(value).toString());
        fanMode::enforce();  // the firmware just reloaded its own fan curves
        res = s->describe();
    } else {
        if (key == QLatin1String("charge_limit") && chargeLimit::fullOnceActive())
            chargeLimit::stopFullOnce(QStringLiteral("manual"), false);  // a hand-picked limit ends "100% once"
        res = settings::set(key, value);
        if (key == QLatin1String("charge_limit")) config::update({{"charge_limit_boot", res["value"]}});  // sticks, like the Fans page mode
    }
    config::update({{"active_profile", QJsonValue::Null}});
    return ok(res);
}

QJsonObject fansAnswer() { return json::merged(fans::readAll(), fanMode::state()); }

QJsonObject objectField(const QJsonObject &body, const QString &name) {
    const QJsonValue v = body[name];
    if (v.isNull() || v.isUndefined()) return {};
    if (!v.isObject()) throw BadRequest{name + QStringLiteral(" must be a JSON object")};
    return v.toObject();
}

QJsonObject profilesAnswer() {
    QJsonObject cfg = config::get();
    cfg["stability_on"] = stability::isOn();
    return {{"profiles", profiles::list()}, {"config", cfg}};
}

Reply editFanCurve(int fan, const QJsonObject &body) {
    if (py::truthy(body["reset"])) fans::reset(fan);
    else if (body.contains(QStringLiteral("points")))
        fans::setCurve(fan, body["points"], body.contains(QStringLiteral("custom")) ? py::truthy(body["custom"]) : true);
    else if (body.contains(QStringLiteral("custom"))) fans::setMode(fan, py::truthy(body["custom"]));
    else return error(QStringLiteral("nothing to do"));
    fanMode::rememberCustom();  // hand edits become the "custom" fan mode and stick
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
                if (!good) return error(QStringLiteral("invalid literal for int() with base 10: %1").arg(py::repr(c.toString())));
            } else if (c.isDouble()) n = static_cast<qint64>(c.toDouble());
            else if (c.isBool()) n = c.toBool() ? 1 : 0;
            else return error(QStringLiteral("int() argument must be a string, a bytes-like object or a real number, not '%1'").arg(c.isNull() ? QStringLiteral("NoneType") : QStringLiteral("list")));
            rgb.append(n);
        }
    }
    QJsonValue speed = body.contains(QStringLiteral("speed")) ? body["speed"] : QJsonValue(0);
    if (speed.isString()) {
        bool good = false;
        const qint64 n = speed.toString().trimmed().toLongLong(&good);
        if (!good) return error(QStringLiteral("invalid literal for int() with base 10: %1").arg(py::repr(speed.toString())));
        speed = n;
    } else if (speed.isBool()) speed = speed.toBool() ? 1 : 0;
    else if (speed.isDouble()) speed = static_cast<qint64>(speed.toDouble());
    else return error(QStringLiteral("int() argument must be a string, a bytes-like object or a real number, not 'NoneType'"));
    keyboard::set(py::str(body["mode"]), rgb, speed);
    return ok(keyboard::state());
}


// "/api/profiles/Caf%C3%A9/apply" -> "", "api", "profiles", "Café", "apply": the path split at "/" first, then each piece read as a URL does.
// A piece that reads as a "/" (%2F) or a NUL gives no pieces at all: Flask never matches such a path either, and no piece may ever reach a file name as a path.
QStringList splitPath(const QString &path) {
    QStringList seg = path.split(QLatin1Char('/'));
    for (QString &s : seg) {
        if (!s.contains(QLatin1Char('%'))) continue;
        s = QUrl::fromPercentEncoding(s.toUtf8());
        if (s.contains(QLatin1Char('/')) || s.contains(QChar(0))) return {};
    }
    return seg;
}

}  // namespace

namespace api {

Reply handle(const QString &method, const QString &pathAndQuery, const QJsonValue &rawBody) {
    const QString path = pathAndQuery.section(QLatin1Char('?'), 0, 0);
    const QStringList seg = splitPath(path);  // "", "api", ...
    if (seg.isEmpty()) return error(QStringLiteral("not found"), 404);
    auto is = [&](const char *m) { return method == QLatin1String(m); };
    auto wrong = [&] { return error(QStringLiteral("method not allowed"), 405); };
    try {
        if (seg.size() < 3 || !seg[0].isEmpty() || seg[1] != QLatin1String("api")) return error(QStringLiteral("not found"), 404);
        const QString area = seg[2];

        if (seg.size() == 3 && area == QLatin1String("sensors")) return is("GET") ? ok(sensors::snapshot()) : wrong();
        if (seg.size() == 3 && area == QLatin1String("settings")) return is("GET") ? ok(settings::describeAll()) : wrong();
        if (seg.size() == 4 && area == QLatin1String("settings") && !seg[3].isEmpty()) {
            if (!is("POST")) return wrong();
            return changeSetting(seg[3], objectBody(rawBody));
        }
        if (seg.size() == 3 && area == QLatin1String("fans")) return is("GET") ? ok(fansAnswer()) : wrong();
        if (seg.size() == 4 && area == QLatin1String("fans") && seg[3] == QLatin1String("mode")) {
            if (!is("POST")) return wrong();
            const QJsonObject body = objectBody(rawBody);
            const QJsonObject results = fanMode::setMode(py::str(body["mode"]));
            return ok(json::merged(fansAnswer(), {{"results", results}}));
        }
        if (seg.size() == 4 && area == QLatin1String("fans")) {
            bool isNumber = false;
            const int fan = seg[3].toInt(&isNumber);
            if (!isNumber || seg[3].isEmpty() || !seg[3].at(0).isDigit()) return error(QStringLiteral("not found"), 404);
            if (!is("POST")) return wrong();
            return editFanCurve(fan, objectBody(rawBody));
        }
        if (seg.size() == 3 && area == QLatin1String("keyboard")) {
            if (is("GET")) return ok(keyboard::state());
            if (is("POST")) return setKeyboard(objectBody(rawBody));
            return wrong();
        }

        // ---- profiles
        if (area == QLatin1String("profiles")) {
            if (seg.size() == 3) {
                if (is("GET")) return ok(profilesAnswer());
                if (!is("POST")) return wrong();
                const QJsonObject body = objectBody(rawBody);
                profiles::saveCurrent(body.contains(QStringLiteral("name")) ? py::str(body["name"]) : QString(),
                                      body.contains(QStringLiteral("description")) ? py::str(body["description"]) : QString(),
                                      body.contains(QStringLiteral("include_fans")) ? py::truthy(body["include_fans"]) : true);
                return ok(profilesAnswer());
            }
            if (seg.size() == 4 && !seg[3].isEmpty()) {
                if (!is("DELETE")) return wrong();
                profiles::remove(seg[3]);
                return ok(profilesAnswer());
            }
            if (seg.size() == 5 && seg[4] == QLatin1String("apply")) {
                if (!is("POST")) return wrong();
                objectBody(rawBody);
                try {
                    return ok(QJsonObject{{"results", profiles::apply(seg[3])}});
                } catch (const Failure &e) {
                    return error(e.message, 404);
                }
            }
            if (seg.size() == 5 && seg[4] == QLatin1String("boot")) {
                if (!is("POST")) return wrong();
                const QJsonObject body = objectBody(rawBody);
                try {
                    profiles::setBoot(!body.contains(QStringLiteral("enabled")) || py::truthy(body["enabled"]) ? std::optional<QString>(seg[3]) : std::nullopt);
                } catch (const Failure &e) {
                    return error(e.message, 404);
                }
                return ok(profilesAnswer());
            }
        }
        if (seg.size() == 3 && area == QLatin1String("reset")) {
            if (!is("POST")) return wrong();
            return ok(QJsonObject{{"results", profiles::factoryReset(py::truthy(objectBody(rawBody)["delete_profiles"]))}});
        }

        // ---- Stability mode
        if (area == QLatin1String("stability")) {
            if (seg.size() == 3) {
                if (is("GET")) return ok(stability::state());
                if (!is("POST")) return wrong();
                const bool on = py::truthy(objectBody(rawBody)["enabled"]);
                const QJsonObject results = on ? stability::turnOn() : stability::turnOff();
                return ok(QJsonObject{{"results", results}, {"config", config::get()}, {"state", stability::state()}});
            }
            if (seg.size() == 4 && is("POST")) {
                const QJsonObject body = objectBody(rawBody);
                if (seg[3] == QLatin1String("config")) {
                    const QJsonObject results = stability::update(objectField(body, QStringLiteral("items")), objectField(body, QStringLiteral("fans")));
                    return ok(QJsonObject{{"results", results}, {"state", stability::state()}});
                }
                if (seg[3] == QLatin1String("reset")) {
                    const QJsonValue key = body["key"];
                    if (!key.isNull() && !key.isUndefined() && !key.isString()) return error(QStringLiteral("key must be text"));
                    const QJsonObject results = stability::reset(key.isString() ? std::optional<QString>(key.toString()) : std::nullopt);
                    return ok(QJsonObject{{"results", results}, {"state", stability::state()}});
                }
                if (seg[3] == QLatin1String("section")) {
                    const QJsonObject results = stability::setSection(py::str(body["section"]), py::str(body["mode"]));
                    return ok(QJsonObject{{"results", results}, {"state", stability::state()}});
                }
                if (seg[3] == QLatin1String("boot")) {
                    stability::setBoot(py::truthy(body["enabled"]));
                    return ok(stability::state());
                }
            }
        }

        // ---- charge to 100% once
        if (seg.size() == 4 && area == QLatin1String("battery") && seg[3] == QLatin1String("full-once")) {
            if (is("GET")) return ok(chargeLimit::fullOnceState());
            if (!is("POST")) return wrong();
            const QJsonObject body = objectBody(rawBody);
            if (!body.contains(QStringLiteral("enabled")) || py::truthy(body["enabled"])) return ok(chargeLimit::startFullOnce());
            return ok(chargeLimit::stopFullOnce(QStringLiteral("cancelled")));
        }

        // ---- backup
        if (seg.size() >= 3 && area == QLatin1String("backup")) {
            if (seg.size() == 3) return is("GET") ? ok(backup::exportAll()) : wrong();
            if (seg.size() == 4 && seg[3] == QLatin1String("inspect")) {
                if (!is("POST")) return wrong();
                return ok(backup::inspect(objectBody(rawBody)["data"]));
            }
            if (seg.size() == 4 && seg[3] == QLatin1String("restore")) {
                if (!is("POST")) return wrong();
                const QJsonObject body = objectBody(rawBody);
                QJsonValue parts = body.contains(QStringLiteral("parts")) ? body["parts"] : QJsonValue(QJsonArray{"profiles", "stability", "preferences"});
                if (!parts.isArray()) return error(QStringLiteral("parts must be a list"));
                return ok(backup::restore(body["data"], parts.toArray()));
            }
        }

        // ---- this laptop
        if (seg.size() == 3 && area == QLatin1String("system")) return is("GET") ? ok(systemInfo::info()) : wrong();
        if (seg.size() == 4 && area == QLatin1String("system") && seg[3] == QLatin1String("warranty")) return is("POST") ? ok(systemInfo::setWarranty(objectBody(rawBody))) : wrong();
        if (seg.size() == 3 && area == QLatin1String("status")) {
            if (!is("GET")) return wrong();
            const QUrlQuery q(pathAndQuery.section(QLatin1Char('?'), 1));
            return ok(systemInfo::status(!q.queryItemValue(QStringLiteral("crash"), QUrl::FullyDecoded).isEmpty()));
        }

        // ---- the repair report
        if (area == QLatin1String("report")) {
            if (seg.size() == 3) {
                if (!is("GET")) return wrong();
                const QUrlQuery q(pathAndQuery.section(QLatin1Char('?'), 1));
                qint64 days = 30;
                QString why;
                if (q.hasQueryItem(QStringLiteral("days")) && !py::intFromText(q.queryItemValue(QStringLiteral("days"), QUrl::FullyDecoded), &days, &why)) return error(why);
                return ok(repairReport::build(static_cast<int>(std::clamp<qint64>(days, -1, 100000))));
            }
            if (seg.size() == 4 && seg[3] == QLatin1String("exclude")) {
                if (!is("POST")) return wrong();
                static const QRegularExpression bootId(QStringLiteral("^[0-9a-f]{32}$"));
                const QJsonObject body = objectBody(rawBody);
                const QString boot = body.contains(QStringLiteral("boot")) ? py::str(body["boot"]) : QString();
                if (!bootId.match(boot).hasMatch()) return error(QStringLiteral("bad session id"));
                return ok(QJsonObject{{"excluded", repairReport::setExcluded(boot, !body.contains(QStringLiteral("excluded")) || py::truthy(body["excluded"]))}});
            }
            if (seg.size() == 4 && seg[3] == QLatin1String("symptoms")) {
                if (!is("POST")) return wrong();
                const QJsonObject body = objectBody(rawBody);
                return ok(repairReport::saveSymptoms(body.contains(QStringLiteral("symptoms")) ? py::str(body["symptoms"]) : QString()));
            }
        }

        // ---- crash tests
        if (area == QLatin1String("diag") && seg.size() >= 3 && !(seg.size() == 4 && seg[3] == QLatin1String("crashes"))) {
            if (seg.size() == 3) return is("GET") ? ok(crashdiag::status()) : wrong();
            const QString what = seg[3];
            if (seg.size() == 4 && what == QLatin1String("start")) {
                if (!is("POST")) return wrong();
                const QJsonObject body = objectBody(rawBody);
                const QString test = py::str(body["test"]);
                qint64 minutes = 10;
                QString why;
                if (body.contains(QStringLiteral("minutes")) && !py::intFromValue(body["minutes"], &minutes, &why)) return error(why);
                return ok(crashdiag::start(test, minutes));
            }
            if (seg.size() == 4 && what == QLatin1String("stop")) return is("POST") ? ok(crashdiag::stop()) : wrong();
            if (seg.size() == 4 && what == QLatin1String("mark")) return is("POST") ? ok(crashdiag::mark(py::str(objectBody(rawBody)["area"]))) : wrong();
            if (seg.size() == 4 && what == QLatin1String("logs")) {
                if (!is("GET")) return wrong();
                return ok(QJsonObject{{"logs", crashdiag::logs()}, {"results", crashdiag::results()}});
            }
            if (seg.size() == 5 && what == QLatin1String("logs")) {
                if (!is("GET")) return wrong();
                try {
                    return ok(crashdiag::readLog(seg[4]));
                } catch (const Failure &e) {
                    return error(e.message, 404);
                }
            }
            if (seg.size() == 4 && what == QLatin1String("report")) return is("GET") ? ok(QJsonObject{{"report", crashdiag::report()}}) : wrong();
        }

        // ---- processes
        if (area == QLatin1String("processes") && (seg.size() == 3 || (seg.size() == 4 && seg[3] == QLatin1String("clean")))) {
            if (seg.size() == 3) {
                if (!is("GET")) return wrong();
                const QUrlQuery q(pathAndQuery.section(QLatin1Char('?'), 1));
                qint64 limit = 50;
                if (q.hasQueryItem(QStringLiteral("limit"))) {
                    bool good = false;
                    limit = q.queryItemValue(QStringLiteral("limit"), QUrl::FullyDecoded).trimmed().toLongLong(&good);
                    if (!good) return error(QStringLiteral("limit must be a whole number"));
                    if (limit < 0) return error(QStringLiteral("limit must be 0 or more"));
                }
                return ok(processes::list(static_cast<int>(std::min<qint64>(limit, 1000000))));
            }
            if (!is("POST")) return wrong();
            const QJsonObject body = objectBody(rawBody);
            return ok(processes::dropCaches(body.contains(QStringLiteral("compact")) && py::truthy(body["compact"])));
        }

        // ---- black box
        if (seg.size() == 3 && area == QLatin1String("blackbox")) {
            if (is("GET")) return ok(blackbox::status());
            if (!is("POST")) return wrong();
            config::update({{"blackbox", py::truthy(objectBody(rawBody)["enabled"])}});
            return ok(blackbox::status());
        }

        if (area == QLatin1String("blackbox") && seg.size() >= 4) {
            static const QRegularExpression bootId(QStringLiteral("^[0-9a-f]{32}$"));
            if (seg[3] == QLatin1String("crashes") && seg.size() == 4) {
                if (!is("GET")) return wrong();
                const QJsonValue seen = config::get()["crash_seen"];
                return ok(QJsonObject{{"crashes", blackbox::crashEvents()}, {"seen", json::orNull(seen)}});
            }
            if (seg[3] == QLatin1String("crashes") && seg.size() == 5) {
                if (!is("GET")) return wrong();
                const auto detail = bootId.match(seg[4]).hasMatch() ? blackbox::crashDetail(seg[4]) : std::nullopt;
                return detail ? ok(*detail) : error(QStringLiteral("no recording for that session"), 404);
            }
            if (seg[3] == QLatin1String("seen") && seg.size() == 4) {
                if (!is("POST")) return wrong();
                const QJsonObject body = objectBody(rawBody);
                const QString boot = body.contains(QStringLiteral("boot")) ? py::str(body["boot"]) : QString();
                if (!bootId.match(boot).hasMatch()) return error(QStringLiteral("bad session id"));
                config::update({{"crash_seen", boot}});
                return ok(QJsonObject{{"seen", boot}});
            }
        }
        if (seg.size() == 3 && area == QLatin1String("history")) {
            if (!is("GET")) return wrong();
            const QUrlQuery q(pathAndQuery.section(QLatin1Char('?'), 1));
            return ok(blackbox::history(q.hasQueryItem(QStringLiteral("range")) ? q.queryItemValue(QStringLiteral("range"), QUrl::FullyDecoded) : QStringLiteral("24h")));
        }
        if (seg.size() == 4 && area == QLatin1String("diag") && seg[3] == QLatin1String("crashes")) {
            if (!is("GET")) return wrong();
            return ok(QJsonObject{{"boots", crashdiag::crashHistory()}, {"now", timestamp::now()}});
        }

        // ---- night light (Hyprland only)
        if (seg.size() == 3 && area == QLatin1String("nightlight")) {
            if (is("GET")) return ok(nightLight::describe());
            if (!is("POST")) return wrong();
            const QJsonObject body = objectBody(rawBody);
            return ok(nightLight::setMode(py::str(body["mode"]), body));
        }

        // ---- pointer speed
        if (area == QLatin1String("pointer")) {
            if (seg.size() == 3) return is("GET") ? ok(pointer::describe()) : wrong();
            if (seg.size() == 4 && seg[3] == QLatin1String("input-lua")) {
                if (is("GET")) return ok(pointer::inputLua());
                if (!is("POST")) return wrong();
                const QJsonObject body = objectBody(rawBody);
                return ok(pointer::setInputLua(body.contains(QStringLiteral("content")) ? body["content"] : QJsonValue(QString())));
            }
            if (seg.size() == 4 && !seg[3].isEmpty()) {
                if (!is("POST")) return wrong();
                const QJsonObject body = objectBody(rawBody);
                if (!body.contains(QStringLiteral("value"))) return error(QStringLiteral("missing 'value'"));
                double v = 0;
                QString why;
                if (!py::floatFromValue(body["value"], &v, &why)) return error(why);
                return ok(pointer::set(seg[3], v));
            }
        }

        // ---- which GPU draws the desktop
        if (area == QLatin1String("gpu") && seg.size() >= 4 && seg[3] == QLatin1String("desktop-mode")) {
            if (seg.size() == 4 && is("GET")) return ok(gpuMode::describe());
            if (seg.size() == 4 && is("POST")) {
                const QJsonObject body = objectBody(rawBody);
                return ok(gpuMode::setMode(py::str(body.contains(QStringLiteral("mode")) ? body["mode"] : QJsonValue(QString())).trimmed()));
            }
            if (seg.size() == 5 && seg[4] == QLatin1String("restart")) return is("POST") ? ok(gpuMode::restartSession()) : wrong();
            if (seg.size() == 4) return wrong();
        }

        // ---- displays
        if (area == QLatin1String("monitors")) {
            if (seg.size() == 3) return is("GET") ? ok(monitors::describe()) : wrong();
            if (seg.size() == 4 && !is("POST") && (seg[3] == QLatin1String("arrange") || seg[3] == QLatin1String("project") || seg[3] == QLatin1String("keep") ||
                                                  seg[3] == QLatin1String("revert") || seg[3] == QLatin1String("identify")))
                return wrong();
            if (seg.size() == 4 && seg[3] == QLatin1String("arrange")) {
                const QJsonObject body = objectBody(rawBody);
                return ok(monitors::arrange(body.contains(QStringLiteral("monitors")) ? body["monitors"] : QJsonValue(QJsonArray()), py::truthy(body["confirm"])));
            }
            if (seg.size() == 4 && seg[3] == QLatin1String("project")) {
                const QJsonObject body = objectBody(rawBody);
                return ok(monitors::project(body.contains(QStringLiteral("mode")) ? py::str(body["mode"]) : QString(), body["name"], py::truthy(body["confirm"])));
            }
            if (seg.size() == 4 && seg[3] == QLatin1String("keep")) return ok(monitors::keep());
            if (seg.size() == 4 && seg[3] == QLatin1String("revert")) return ok(monitors::revert());
            if (seg.size() == 4 && seg[3] == QLatin1String("identify")) return error(QStringLiteral("the numbers on the displays are not available yet"));
        }

        // ---- workspaces (Hyprland only)
        if (area == QLatin1String("workspaces")) {
            if (seg.size() == 3) return is("GET") ? ok(workspaces::describe()) : wrong();
            if (seg.size() == 4 && (seg[3] == QLatin1String("switch") || seg[3] == QLatin1String("move"))) {
                if (!is("POST")) return wrong();
                const QJsonObject body = objectBody(rawBody);
                if (!body.contains(QStringLiteral("workspace"))) return error(QStringLiteral("'workspace'"));
                qint64 n = 0;
                QString why;
                if (seg[3] == QLatin1String("move")) {
                    // Python reads the address first, then the number: a bad number is what is reported
                    if (!py::intFromValue(body["workspace"], &n, &why)) return error(why);
                    return ok(workspaces::move(body.contains(QStringLiteral("address")) ? py::str(body["address"]) : QString(), n,
                                               body.contains(QStringLiteral("follow")) && py::truthy(body["follow"])));
                }
                if (!py::intFromValue(body["workspace"], &n, &why)) return error(why);
                return ok(workspaces::switchTo(n));
            }
        }

        // ---- alerts (the settings, the test button; the watching comes with the black box)
        if (area == QLatin1String("alerts")) {
            if (seg.size() == 3) {
                if (is("GET")) return ok(alerts::state());
                if (!is("POST")) return wrong();
                const QJsonObject body = objectBody(rawBody);
                objectField(body, QStringLiteral("items"));
                return ok(alerts::update(body));
            }
            if (seg.size() == 4 && seg[3] == QLatin1String("test")) {
                if (!is("POST")) return wrong();
                return ok(alerts::test());
            }
            if (seg.size() == 4 && seg[3] == QLatin1String("recent")) {
                if (!is("DELETE")) return wrong();
                alerts::clearRecent();
                return ok(alerts::state());
            }
        }
        return error(QStringLiteral("not found"), 404);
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
    const QString path = pathAndQuery.section(QLatin1Char('?'), 0, 0);
    const QStringList seg = splitPath(path);
    if (seg.isEmpty()) return done(error(QStringLiteral("not found"), 404));
    if (seg.size() >= 4 && seg[0].isEmpty() && seg[1] == QLatin1String("api") && seg[2] == QLatin1String("docker")) {
        const QUrlQuery query(pathAndQuery.contains(QLatin1Char('?')) ? pathAndQuery.section(QLatin1Char('?'), 1) : QString());
        docker::handle(method, seg, query, body, std::move(done));
        return;
    }
    done(handle(method, pathAndQuery, body));
}

}  // namespace api
