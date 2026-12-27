#include "tuning/fanmode.h"

#include "base/config.h"
#include "base/failure.h"
#include "hardware/fans.h"
#include "tuning/profiles.h"
#include "tuning/stability.h"

#include <algorithm>

// Fan mode that sticks: "default" (factory firmware curves), "stability" (the anti-freeze curve), "performance"
// (faster, for long heavy loads) or "custom" (the user's own curves). The firmware reloads its own curves after a
// reboot, after sleep and whenever the performance mode changes, so enforce() is called after each of those. Stability
// mode's own fan option wins while Stability mode is on.
namespace fanMode {

namespace {

const QStringList MODES{"default", "stability", "performance", "custom"};

// (fan spec to apply, who decides it)
std::pair<QJsonValue, QString> desired() {
    const QJsonObject presets = fans::presets();
    if (stability::isOn()) {
        const QJsonObject fan = stability::settingsConfig()["fans"].toObject();
        if (fan["enabled"].toBool())
            return {fans::bothOnCurve(presets[fan["preset"].toString()]), QStringLiteral("stability_mode")};
    }
    const QString m = mode();
    if (m == QLatin1String("stability")) return {fans::bothOnCurve(presets["stability"]), QStringLiteral("stability")};
    if (m == QLatin1String("performance"))
        return {fans::bothOnCurve(presets["performance"]), QStringLiteral("performance")};
    if (m == QLatin1String("custom")) {
        const QJsonObject custom = config::get().value(QStringLiteral("fan_custom")).toObject();
        if (!custom.isEmpty()) return {custom, QStringLiteral("custom")};
    }
    return {QJsonObject{{"1", QJsonObject{{"custom", false}}}, {"2", QJsonObject{{"custom", false}}}},
            QStringLiteral("default")};
}

} // namespace

bool isMode(const QJsonValue &v) { return v.isString() && MODES.contains(v.toString()); }

QString mode() {
    const QJsonValue m = config::get().value(QStringLiteral("fan_mode"));
    return isMode(m) ? m.toString() : QStringLiteral("default");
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
    return {{"mode", mode()}, {"controlled_by", desired().second}, {"stability_curve", fans::presets()["stability"]}};
}

// Called after the user edits curves on the Fans page: keep them as 'custom'.
void rememberCustom() {
    const QJsonObject spec = fans::currentSpec();
    const bool any =
        std::any_of(spec.begin(), spec.end(), [](const QJsonValue &fan) { return fan.toObject()["custom"].toBool(); });
    if (any)
        config::update({{"fan_mode", "custom"}, {"fan_custom", spec}});
    else
        config::update({{"fan_mode", "default"}, {"fan_custom", QJsonValue::Null}});
}

} // namespace fanMode
