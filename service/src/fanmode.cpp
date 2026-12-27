#include "tuning.h"

#include "config.h"
#include "hardware.h"

// Fan mode that sticks: "default" (factory firmware curves), "stability" (the anti-freeze curve), "performance" (faster, for long heavy
// loads) or "custom" (the user's own curves). The firmware reloads its own curves after a reboot, after sleep and whenever the performance
// mode changes, so enforce() is called after each of those. Stability mode's own fan option wins while Stability mode is on.
namespace fanMode {

static const QStringList MODES{"default", "stability", "performance", "custom"};

QString mode() {
    const QJsonValue m = config::get().value(QStringLiteral("fan_mode"));
    return m.isString() && MODES.contains(m.toString()) ? m.toString() : QStringLiteral("default");
}

static QJsonObject allFans(bool custom, const QJsonValue &points = QJsonValue()) {
    QJsonObject o;
    for (int n : {1, 2}) o.insert(QString::number(n), custom ? QJsonObject{{"custom", true}, {"points", points}} : QJsonObject{{"custom", false}});
    return o;
}

// (fan spec to apply, who decides it)
static std::pair<QJsonValue, QString> desired() {
    const QJsonObject presets = fans::presetsObject();
    if (stability::isOn()) {
        const QJsonObject fan = stability::settingsConfig()["fans"].toObject();
        if (fan["enabled"].toBool()) return {allFans(true, presets[fan["preset"].toString()]), QStringLiteral("stability_mode")};
    }
    const QString m = mode();
    if (m == QLatin1String("stability")) return {allFans(true, presets["stability"]), QStringLiteral("stability")};
    if (m == QLatin1String("performance")) return {allFans(true, presets["performance"]), QStringLiteral("performance")};
    if (m == QLatin1String("custom")) {
        const QJsonObject custom = config::get().value(QStringLiteral("fan_custom")).toObject();
        if (!custom.isEmpty()) return {custom, QStringLiteral("custom")};
    }
    return {allFans(false), QStringLiteral("default")};
}

QJsonObject enforce() {
    if (!fans::available()) return {};
    return profiles::applyFans(desired().first);
}

QJsonObject setMode(const QString &m) {
    if (m != QLatin1String("default") && m != QLatin1String("stability") && m != QLatin1String("performance"))
        throw Failure{QStringLiteral("mode must be 'default', 'stability' or 'performance' (edit a curve for custom)")};
    config::update({{"fan_mode", m}});
    return enforce();
}

QJsonObject state() {
    return {{"mode", mode()}, {"controlled_by", desired().second}, {"stability_curve", fans::presetsObject()["stability"]}};
}

// Called after the user edits curves on the Fans page: keep them as 'custom'.
void rememberCustom() {
    const QJsonArray now = fans::readAll()["fans"].toArray();
    QJsonObject spec;
    bool any = false;
    for (const QJsonValue &f : now) {
        const QJsonObject o = f.toObject();
        spec.insert(QString::number(o["fan"].toInt()), QJsonObject{{"custom", o["custom"]}, {"points", o["points"]}});
        any = any || o["custom"].toBool();
    }
    if (any) config::update({{"fan_mode", "custom"}, {"fan_custom", spec}});
    else config::update({{"fan_mode", "default"}, {"fan_custom", QJsonValue::Null}});
}

}  // namespace fanMode
