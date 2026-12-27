#include "statustext.h"

#include <QJsonArray>
#include <QJsonValue>

#include <cmath>

namespace statustext {

bool truthy(const QJsonValue &v) {
    switch (v.type()) {
    case QJsonValue::Bool: return v.toBool();
    case QJsonValue::Double: return v.toDouble() != 0;
    case QJsonValue::String: return !v.toString().isEmpty();
    case QJsonValue::Array: return !v.toArray().isEmpty();
    case QJsonValue::Object: return !v.toObject().isEmpty();
    default: return false;
    }
}

// A value as text: a missing key is `missing`, null prints "None" and true "True" (scripts may match on it), a whole
// number has no ".0"
QString shown(const QJsonObject &s, const QString &key, const QString &missing) {
    if (!s.contains(key)) return missing;
    const QJsonValue v = s.value(key);
    if (v.isNull()) return QStringLiteral("None");
    if (v.isString()) return v.toString();
    if (v.isBool()) return v.toBool() ? QStringLiteral("True") : QStringLiteral("False");
    const double d = v.toDouble();
    return d == std::floor(d) && std::abs(d) < 1e15 ? QString::number(static_cast<qlonglong>(d))
                                                    : QString::number(d, 'g', 15);
}

QString temp(const QJsonValue &v) {
    return v.isDouble() ? QStringLiteral("%1°C").arg(static_cast<qlonglong>(std::nearbyint(v.toDouble())))
                        : QStringLiteral("—");
}

QString modeName(const QString &profile) {
    if (profile == QLatin1String("quiet") || profile == QLatin1String("low-power")) return QStringLiteral("Silent");
    if (profile == QLatin1String("balanced")) return QStringLiteral("Balanced");
    if (profile == QLatin1String("performance")) return QStringLiteral("Turbo");
    return profile.isEmpty() ? QStringLiteral("?") : profile;
}

QStringList describe(const QJsonObject &s) {
    const QString profile = s.value(QStringLiteral("profile")).toString();
    const QString gpu = s.value(QStringLiteral("gpu_state")).toString() == QLatin1String("suspended")
                            ? QStringLiteral("asleep")
                            : temp(s.value(QStringLiteral("gpu_temp")));
    QStringList fans;
    for (const QJsonValue &f : s.value(QStringLiteral("fans")).toArray())
        if (!f.isNull()) fans << shown(QJsonObject{{QStringLiteral("f"), f}}, QStringLiteral("f"), QString());
    const QString fanText = fans.isEmpty() ? QStringLiteral("—") : fans.join(QStringLiteral(" / "));
    const QString fanMode =
        s.contains(QStringLiteral("fan_mode")) ? shown(s, QStringLiteral("fan_mode"), {}) : QStringLiteral("default");
    const QString power =
        truthy(s.value(QStringLiteral("ac"))) ? QStringLiteral("on charger") : QStringLiteral("on battery");
    const double mhz = truthy(s.value(QStringLiteral("cpu_mhz"))) ? s.value(QStringLiteral("cpu_mhz")).toDouble() : 0;

    QStringList lines;
    lines << QStringLiteral("CoolPilot · %1").arg(s.value(QStringLiteral("device")).toString())
          << QStringLiteral("Stability mode: %1 · Performance mode: %2")
                 .arg(truthy(s.value(QStringLiteral("stability"))) ? QStringLiteral("ON") : QStringLiteral("off"),
                      modeName(profile))
          << QStringLiteral("CPU %1 at %2 GHz · GPU %3")
                 .arg(temp(s.value(QStringLiteral("cpu_temp"))), QString::number(mhz / 1000, 'f', 2), gpu)
          << QStringLiteral("Fans %1 rpm (%2 fan mode)").arg(fanText, fanMode)
          << QStringLiteral("Battery %1% %2 · charge limit %3%%4")
                 .arg(shown(s, QStringLiteral("battery"), QStringLiteral("—")), power,
                      shown(s, QStringLiteral("charge_limit"), QStringLiteral("—")),
                      truthy(s.value(QStringLiteral("full_once"))) ? QStringLiteral(" · charging to 100% once")
                                                                   : QString());
    if (truthy(s.value(QStringLiteral("new_crash"))))
        lines << QStringLiteral("⚠ The laptop froze or restarted recently — open CoolPilot to see what happened");
    return lines;
}

QJsonObject barJson(const QJsonObject *s, const QString &error) {
    const QString icon = QStringLiteral("\U000F0210"); // nerd-font fan, in Omarchy's bar font
    if (!s)
        return {{QStringLiteral("text"), icon + QStringLiteral(" !")},
                {QStringLiteral("tooltip"),
                 QStringLiteral("CoolPilot: %1").arg(error.isEmpty() ? QStringLiteral("not running") : error)},
                {QStringLiteral("class"), QStringLiteral("error")}};

    const bool crash = truthy(s->value(QStringLiteral("new_crash")));
    const bool stability = truthy(s->value(QStringLiteral("stability")));
    QString text = icon + QLatin1Char(' ') + temp(s->value(QStringLiteral("cpu_temp"))).remove(QLatin1Char('C'));
    if (crash) text = QStringLiteral("⚠ ") + text;
    QStringList tip = describe(*s);
    tip << QString() << QStringLiteral("Left-click: open · Right-click: Stability on/off · Middle-click: next mode");

    QJsonArray classes;
    if (stability) classes.append(QStringLiteral("active"));
    if (crash) classes.append(QStringLiteral("crash"));
    const QString profile = s->value(QStringLiteral("profile")).toString();
    return {{QStringLiteral("text"), text},
            {QStringLiteral("tooltip"), tip.join(QLatin1Char('\n'))},
            {QStringLiteral("class"), classes.isEmpty() ? QJsonValue(QStringLiteral("normal")) : QJsonValue(classes)},
            {QStringLiteral("alt"), stability ? QStringLiteral("stability") : profile}};
}

} // namespace statustext
