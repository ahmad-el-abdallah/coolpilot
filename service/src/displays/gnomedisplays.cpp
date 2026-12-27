// GNOME, Wayland and X11, through the D-Bus interface that GNOME Settings uses.
// GNOME saves the arrangement per set of monitors, and asks "Keep these display settings?" by itself.
#include "base/pyformat.h"
#include "displays/displaybackends.h"
#include "displays/displaylayout.h"
#include "displays/gvariant.h"

#include <QHash>
#include <QJsonArray>
#include <QMap>

#include <algorithm>
#include <cmath>

namespace displays {

namespace {

const int SAVE = 2; // 1 = until logout, 2 = saved, after GNOME has asked the user

QStringList dest() {
    return {QStringLiteral("--session"), QStringLiteral("--dest"), QStringLiteral("org.gnome.Mutter.DisplayConfig"),
            QStringLiteral("--object-path"), QStringLiteral("/org/gnome/Mutter/DisplayConfig")};
}

// (serial, monitors, logical monitors, properties), or none when GNOME didn't answer or the answer isn't what it should
// be
struct State {
    qint64 serial = 0;
    QJsonArray monitors, logical;
    QJsonObject props;
};

std::optional<State> state(const Desktop &s) {
    const QString text = output(s, QStringList{QStringLiteral("gdbus"), QStringLiteral("call")} + dest() +
                                       QStringList{QStringLiteral("--method"),
                                                   QStringLiteral("org.gnome.Mutter.DisplayConfig.GetCurrentState")})
                             .value_or(QString());
    if (text.isEmpty()) return std::nullopt;
    const auto v = gvariant::parse(text);
    if (!v || !v->isArray()) return std::nullopt;
    const QJsonArray a = v->toArray();
    if (a.isEmpty()) return std::nullopt;
    if (a.size() != 4 || !a[0].isDouble() || !a[1].isArray() || !a[2].isArray() || !a[3].isObject())
        return std::nullopt;
    return State{static_cast<qint64>(a[0].toDouble()), a[1].toArray(), a[2].toArray(), a[3].toObject()};
}

QString modeText(const QJsonArray &m) {
    return QStringLiteral("%1x%2@%3Hz").arg(m[1].toInteger()).arg(m[2].toInteger()).arg(fixed2(m[3].toDouble()));
}

// {"1920x1080@60.05Hz": the first mode with that text}, in the order GNOME lists them, without the modes that can't be
// chosen
QList<QPair<QString, QJsonArray>> modesOf(const QJsonArray &monitor) {
    QList<QPair<QString, QJsonArray>> out;
    for (const QJsonValue &mv : monitor[1].toArray()) {
        const QJsonArray m = mv.toArray();
        const QJsonObject props = m[6].toObject();
        if (py::truthy(props["is-interlaced"]) || props["refresh-rate-mode"] == QLatin1String("variable")) continue;
        const QString t = modeText(m);
        const bool known = std::any_of(out.begin(), out.end(), [&](const auto &p) { return p.first == t; });
        if (!known) out.append({t, m});
    }
    return out;
}

QList<Monitor> readMonitors(const Desktop &s) {
    QList<Monitor> out;
    const auto st = state(s);
    if (!st) return out;
    for (const QJsonValue &mv : st->monitors) {
        const QJsonArray mon = mv.toArray();
        const QJsonArray ids = mon[0].toArray();
        const QString name = ids[0].toString(), vendor = ids[1].toString(), product = ids[2].toString();
        const QJsonArray modes = mon[1].toArray();
        const QJsonObject mprops = mon[2].toObject();
        QJsonArray place;
        for (const QJsonValue &lv : st->logical) {
            const QJsonArray lm = lv.toArray();
            for (const QJsonValue &spec : lm[5].toArray())
                if (spec.toArray()[0].toString() == name) place = lm;
            if (!place.isEmpty()) break;
        }
        const bool placed = !place.isEmpty();
        QJsonArray now;
        for (const QJsonValue &m : modes)
            if (py::truthy(m.toArray()[6].toObject()["is-current"])) {
                now = m.toArray();
                break;
            }
        const QString first = placed ? place[5].toArray()[0].toArray()[0].toString() : QString();
        QMap<QString, QList<double>> bySize; // insertion order matters for the page: kept in `order`
        QStringList order;
        for (const QJsonValue &mv2 : modes) {
            const QJsonArray m = mv2.toArray();
            const QString size = QStringLiteral("%1x%2").arg(m[1].toInteger()).arg(m[2].toInteger());
            if (bySize.contains(size)) continue;
            QList<double> scales;
            for (const QJsonValue &sv : m[5].toArray()) scales.append(sv.toDouble());
            std::sort(scales.begin(), scales.end());
            if (scales.isEmpty()) scales.append(1.0);
            bySize.insert(size, scales);
            order.append(size);
        }
        QJsonObject scales;
        for (const QString &size : order) {
            QJsonArray list;
            for (double v : bySize[size]) list.append(v);
            scales[size] = list;
        }
        QJsonArray available;
        for (const auto &p : modesOf(mon)) available.append(p.first);
        const QString description = py::truthy(mprops["display-name"])
                                        ? py::str(mprops["display-name"])
                                        : QStringList{vendor, product}.join(QLatin1Char(' ')).trimmed();
        const qint64 turn = placed ? place[3].toInteger() : 0;
        out.append({{"name", name},
                    {"description", description},
                    {"make", ids[1]},
                    {"model", ids[2]},
                    {"serial", ids[3]},
                    {"width", !now.isEmpty() ? now[1] : QJsonValue(0)},
                    {"height", !now.isEmpty() ? now[2] : QJsonValue(0)},
                    {"refresh_rate", !now.isEmpty() ? now[3] : QJsonValue(QJsonValue::Null)},
                    {"x", placed ? place[0] : QJsonValue(0)},
                    {"y", placed ? place[1] : QJsonValue(0)},
                    {"scale", placed ? place[2] : QJsonValue(1.0)},
                    {"transform", static_cast<int>(((turn % 4) + 4) % 4)},
                    {"focused", false},
                    {"disabled", !placed},
                    {"primary", placed && py::truthy(place[4]) && first == name},
                    {"mirror_of", placed && first != name ? QJsonValue(first) : QJsonValue(QJsonValue::Null)},
                    {"available_modes", available},
                    {"scales", scales},
                    {"scaled",
                     !st->props.contains(QStringLiteral("layout-mode")) || st->props["layout-mode"].toInteger() == 1}});
    }
    return out;
}

void apply(const Desktop &s, const displayLayout::Layout &layout) {
    const auto st = state(s);
    if (!st) throw DisplayError{QStringLiteral("GNOME didn't answer")};
    QHash<QString, QList<QPair<QString, QJsonArray>>> modes;
    for (const QJsonValue &mv : st->monitors)
        modes.insert(mv.toArray()[0].toArray()[0].toString(), modesOf(mv.toArray()));
    const auto find = [&](const QString &name, const QString &mode) -> QJsonArray {
        for (const auto &p : modes.value(name))
            if (p.first == mode) return p.second;
        throw DisplayError{QStringLiteral("%1 doesn't offer %2").arg(name, mode)};
    };
    QStringList logical;
    for (const auto &m : layout) {
        if (!m.enabled || !m.mirrorOf.isEmpty()) continue;
        displayLayout::Layout group{m};
        for (const auto &c : layout)
            if (c.mirrorOf == m.name) group.append(c);
        // GNOME only takes the exact scales it offers for a mode
        QList<double> offered;
        for (const QJsonValue &v : find(m.name, m.mode)[5].toArray()) offered.append(v.toDouble());
        if (offered.isEmpty()) offered.append(1.0);
        double scale = offered.first();
        for (double v : offered)
            if (std::fabs(v - m.scale) < std::fabs(scale - m.scale)) scale = v;
        QStringList copies;
        for (const auto &c : group)
            copies.append(QStringLiteral("('%1', '%2', @a{sv} {})").arg(c.name, find(c.name, c.mode)[0].toString()));
        logical.append(
            QStringLiteral("(%1, %2, %3, uint32 %4, %5, [%6])")
                .arg(m.x)
                .arg(m.y)
                .arg(py::floatRepr(scale))
                .arg(m.transform)
                .arg(m.primary ? QStringLiteral("true") : QStringLiteral("false"), copies.join(QStringLiteral(", "))));
    }
    const auto r =
        run(s, QStringList{QStringLiteral("gdbus"), QStringLiteral("call")} + dest() +
                   QStringList{
                       QStringLiteral("--method"), QStringLiteral("org.gnome.Mutter.DisplayConfig.ApplyMonitorsConfig"),
                       QStringLiteral("uint32 %1").arg(st->serial), QStringLiteral("uint32 %1").arg(SAVE),
                       QStringLiteral("[%1]").arg(logical.join(QStringLiteral(", "))), QStringLiteral("@a{sv} {}")});
    if (!r || r->exitCode != 0) {
        const QString said = r ? r->err.trimmed().split(QStringLiteral(": ")).last() : QStringLiteral("no answer");
        throw DisplayError{QStringLiteral("GNOME refused it: %1").arg(said)};
    }
}

} // namespace

const Backend gnome{{QStringLiteral("GNOME"), true, true, true, true}, readMonitors, apply};

} // namespace displays
