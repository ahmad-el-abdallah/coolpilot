#include "api.h"

#include "config.h"
#include "hardware.h"
#include "pyformat.h"
#include "settings.h"
#include "sysfs.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>
#include <QThread>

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

QJsonObject merged(const QJsonObject &a, const QJsonObject &b) {
    QJsonObject out = a;
    for (auto it = b.begin(); it != b.end(); ++it) out.insert(it.key(), it.value());
    return out;
}

// Goes through power-profiles-daemon when it is there, so it doesn't fight us.
void setPlatformProfile(const QString &value) {
    static const QHash<QString, QString> ppd{{"quiet", "power-saver"}, {"low-power", "power-saver"}, {"cool", "power-saver"},
                                             {"balanced", "balanced"}, {"performance", "performance"}};
    const QString tool = QStandardPaths::findExecutable(QStringLiteral("powerprofilesctl"));
    if (!tool.isEmpty() && ppd.contains(value)) {
        QProcess p;
        p.start(tool, {QStringLiteral("set"), ppd[value]});
        if (p.waitForFinished(5000) && p.exitCode() == 0 && p.exitStatus() == QProcess::NormalExit) {
            QThread::msleep(400);  // let the daemon finish writing EPP and the platform profile
            if (settings::find(QStringLiteral("platform_profile"))->get() == value) return;
        }
    }
    settings::set(QStringLiteral("platform_profile"), value);
    QThread::msleep(200);
}

Reply changeSetting(const QString &key, const QJsonObject &body) {
    if (!body.contains(QStringLiteral("value"))) return error(QStringLiteral("missing 'value'"));
    const QJsonValue value = body[QStringLiteral("value")];
    QJsonObject res;
    if (key == QLatin1String("platform_profile")) {
        const Setting *s = settings::find(key);
        setPlatformProfile(s->validate(value).toString());
        // the firmware just reloaded its own fan curves: putting the chosen fan mode back comes with phase 2c
        res = s->describe();
    } else {
        res = settings::set(key, value);
        if (key == QLatin1String("charge_limit")) config::update({{"charge_limit_boot", res["value"]}});  // sticks, like the Fans page mode
    }
    config::update({{"active_profile", QJsonValue::Null}});
    return ok(res);
}

QJsonObject fansAnswer() { return merged(fans::readAll(), fanMode::state()); }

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

}  // namespace

namespace api {

Reply handle(const QString &method, const QString &pathAndQuery, const QJsonValue &rawBody) {
    const QString path = pathAndQuery.section(QLatin1Char('?'), 0, 0);
    const QStringList seg = path.split(QLatin1Char('/'));  // "", "api", ...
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
        return error(QStringLiteral("not found"), 404);
    } catch (const BadRequest &e) {
        return error(e.message);
    } catch (const SettingError &e) {
        return error(e.message);
    } catch (const HardwareError &e) {
        return error(e.message);
    }
}

}  // namespace api
