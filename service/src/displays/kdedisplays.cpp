// KDE Plasma, Wayland and X11, through its own kscreen-doctor. Plasma saves the arrangement itself.
#include "base/jsonutil.h"
#include "base/pyformat.h"
#include "displays/displaybackends.h"
#include "displays/displaylayout.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QMap>

#include <algorithm>

namespace displays {

namespace {

QString rotation(int transform) {
    static const QStringList names{QStringLiteral("none"), QStringLiteral("left"), QStringLiteral("inverted"),
                                   QStringLiteral("right")};
    return names.value(transform);
}

QJsonArray outputs(const Desktop &s) {
    QJsonArray out;
    const QString text = output(s, {QStringLiteral("kscreen-doctor"), QStringLiteral("-j")}).value_or(QString());
    const int brace = text.indexOf(QLatin1Char('{'));
    if (brace < 0) return out;
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(text.mid(brace).toUtf8(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) return out;
    for (const QJsonValue &o : doc.object()["outputs"].toArray())
        if (py::truthy(o.toObject()["connected"])) out.append(o);
    return out;
}

QString modeText(const QJsonObject &m) {
    const QJsonObject size = m["size"].toObject();
    return QStringLiteral("%1x%2@%3Hz")
        .arg(size["width"].toInteger())
        .arg(size["height"].toInteger())
        .arg(fixed2(m["refreshRate"].toDouble()));
}

QList<Monitor> readMonitors(const Desktop &s) {
    const QJsonArray outs = outputs(s);
    QHash<QString, QString> names; // output id -> name
    for (const QJsonValue &v : outs) names.insert(py::str(v.toObject()["id"]), v.toObject()["name"].toString());
    qint64 first = 99;
    bool any = false;
    for (const QJsonValue &v : outs) {
        const QJsonObject o = v.toObject();
        if (py::truthy(o["enabled"]) && !py::truthy(o["replicationSource"])) {
            const qint64 p = o.contains(QStringLiteral("priority")) ? o["priority"].toInteger(99) : 99;
            first = any ? std::min(first, p) : p;
            any = true;
        }
    }
    if (!any) first = 1;
    QList<Monitor> out;
    for (const QJsonValue &v : outs) {
        const QJsonObject o = v.toObject();
        QJsonObject now;
        bool haveNow = false;
        for (const QJsonValue &mv : o["modes"].toArray())
            if (mv.toObject()["id"] == o["currentModeId"] && !haveNow) {
                now = mv.toObject();
                haveNow = true;
            }
        QStringList parts;
        for (const char *k : {"vendor", "model"})
            parts.append(py::truthy(o[QLatin1String(k)]) ? py::str(o[QLatin1String(k)]) : QString());
        const QString description = parts.join(QLatin1Char(' ')).trimmed();
        const qint64 rotationCode = o["rotation"].toInteger(0);
        const int transform = rotationCode == 2 ? 1 : rotationCode == 4 ? 2 : rotationCode == 8 ? 3 : 0;
        QJsonArray modes;
        QStringList seen;
        for (const QJsonValue &mv : o["modes"].toArray()) {
            const QString t = modeText(mv.toObject());
            if (!seen.contains(t)) {
                seen.append(t);
                modes.append(t);
            }
        }
        const QString source = py::str(o["replicationSource"]);
        out.append(
            {{"name", o["name"]},
             {"description", description.isEmpty() ? o["name"].toString() : description},
             {"make", json::orNull(o["vendor"])},
             {"model", json::orNull(o["model"])},
             {"width", haveNow ? now["size"].toObject()["width"] : QJsonValue(0)},
             {"height", haveNow ? now["size"].toObject()["height"] : QJsonValue(0)},
             {"refresh_rate", haveNow ? now["refreshRate"] : QJsonValue(QJsonValue::Null)},
             {"x", o["pos"].toObject()["x"]},
             {"y", o["pos"].toObject()["y"]},
             {"scale", py::truthy(o["scale"]) ? o["scale"] : QJsonValue(1.0)},
             {"transform", transform},
             {"focused", false},
             {"disabled", !py::truthy(o["enabled"])},
             {"primary", py::truthy(o["enabled"]) &&
                             (o.contains(QStringLiteral("priority")) ? o["priority"].toInteger(99) : 99) == first},
             {"mirror_of", py::truthy(o["replicationSource"]) && names.contains(source)
                               ? QJsonValue(names.value(source))
                               : QJsonValue(QJsonValue::Null)},
             {"available_modes", modes}});
    }
    return out;
}

void apply(const Desktop &s, const displayLayout::Layout &layout) {
    QHash<QString, QHash<QString, QString>> ids; // output -> mode text -> mode id (the first of equal texts)
    for (const QJsonValue &v : outputs(s)) {
        const QJsonObject o = v.toObject();
        QHash<QString, QString> modes;
        const QJsonArray list = o["modes"].toArray();
        for (qsizetype i = list.size() - 1; i >= 0; --i)
            modes.insert(modeText(list[i].toObject()), py::str(list[i].toObject()["id"]));
        ids.insert(o["name"].toString(), modes);
    }
    QStringList args;
    int priority = 1;
    for (const auto &m : layout) {
        const QString out = QStringLiteral("output.") + m.name;
        if (!m.enabled) {
            args.append(out + QStringLiteral(".disable"));
            continue;
        }
        if (!ids.value(m.name).contains(m.mode))
            throw DisplayError{QStringLiteral("%1 doesn't offer %2").arg(m.name, m.mode)};
        args += {out + QStringLiteral(".enable"),
                 out + QStringLiteral(".mode.") + ids[m.name][m.mode],
                 QStringLiteral("%1.position.%2,%3").arg(out).arg(m.x).arg(m.y),
                 out + QStringLiteral(".scale.") + scaleText(m.scale),
                 out + QStringLiteral(".rotation.") + rotation(m.transform),
                 out + QStringLiteral(".mirror.") + (m.mirrorOf.isEmpty() ? QStringLiteral("none") : m.mirrorOf),
                 QStringLiteral("%1.priority.%2").arg(out).arg(priority)};
        ++priority; // the layout starts with the main display, and copies come last
    }
    const auto r = run(s, QStringList{QStringLiteral("kscreen-doctor")} + args);
    if (!r || r->exitCode != 0 ||
        (r->out + r->err).contains(QStringLiteral("failed"))) { // it exits with 0 when Plasma says no
        const QString said = r ? (!r->err.isEmpty() ? r->err : r->out).trimmed() : QStringLiteral("no answer");
        throw DisplayError{QStringLiteral("Plasma refused it: %1").arg(said)};
    }
}

} // namespace

const Backend kde{{QStringLiteral("KDE Plasma"), true, true, false, false}, readMonitors, apply};

} // namespace displays
