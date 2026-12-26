#include "hardware.h"

#include "config.h"
#include "pyformat.h"
#include "sysfs.h"

#include <QJsonArray>

namespace {

constexpr int POINTS = 8;

QJsonArray curve(std::initializer_list<std::pair<int, int>> pts) {
    QJsonArray a;
    for (const auto &p : pts) a.append(QJsonArray{p.first, p.second});
    return a;
}

// Temps and pwm (0-255) for 8 points; used for both fans. "stability": fans never stop and ramp early and smoothly,
// so the chips stay steadier (fewer heat swings, less stress on weak solder joints).
QJsonObject presets() {
    return {
        {"stability", curve({{30, 60}, {40, 75}, {50, 95}, {58, 120}, {66, 150}, {74, 190}, {82, 230}, {88, 255}})},
        {"silent", curve({{45, 0}, {55, 20}, {65, 40}, {72, 60}, {78, 90}, {84, 130}, {90, 190}, {95, 255}})},
        {"balanced", curve({{40, 10}, {50, 35}, {60, 60}, {68, 90}, {75, 120}, {82, 160}, {88, 210}, {94, 255}})},
        {"performance", curve({{35, 20}, {45, 45}, {55, 80}, {62, 120}, {70, 170}, {77, 210}, {84, 240}, {90, 255}})},
        {"cool", curve({{35, 40}, {45, 70}, {55, 100}, {62, 130}, {70, 170}, {77, 210}, {84, 245}, {90, 255}})},
        {"max", curve({{30, 255}, {40, 255}, {48, 255}, {56, 255}, {64, 255}, {72, 255}, {80, 255}, {88, 255}})},
    };
}

QString label(int fan) { return fan == 1 ? QStringLiteral("CPU fan") : QStringLiteral("GPU fan"); }

std::optional<QString> dir() { return sysfs::findHwmon(QStringLiteral("asus_custom_fan_curve")); }

QString curveFile(const QString &d, int fan, int i, const char *what) {
    return QStringLiteral("%1/pwm%2_auto_point%3_%4").arg(d).arg(fan).arg(i).arg(QLatin1String(what));
}

}  // namespace

namespace fans {

bool available() { return dir().has_value(); }

QJsonObject readAll() {
    const auto d = dir();
    if (!d) return {{"available", false}, {"fans", QJsonArray()}};
    QJsonArray list;
    for (int n : {1, 2}) {
        if (!sysfs::exists(QStringLiteral("%1/pwm%2_enable").arg(*d).arg(n))) continue;
        QJsonArray pts;
        for (int i = 1; i <= POINTS; ++i)
            pts.append(QJsonArray{static_cast<qint64>(sysfs::readInt(curveFile(*d, n, i, "temp")).value_or(0)),
                                  static_cast<qint64>(sysfs::readInt(curveFile(*d, n, i, "pwm")).value_or(0))});
        list.append(QJsonObject{{"fan", n}, {"label", label(n)},
                                {"custom", sysfs::readInt(QStringLiteral("%1/pwm%2_enable").arg(*d).arg(n)) == 1}, {"points", pts}});
    }
    return {{"available", true}, {"fans", list}, {"presets", presets()}};
}

static QList<QPair<qint64, qint64>> validate(const QJsonValue &points) {
    if (!points.isArray() || points.toArray().size() != POINTS)
        throw HardwareError{QStringLiteral("curve needs exactly %1 points").arg(POINTS)};
    QList<QPair<qint64, qint64>> out;
    for (const QJsonValue &pt : points.toArray()) {
        qint64 t = 0, w = 0;
        if (!pt.isArray() || pt.toArray().size() != 2 || !py::wholeNumber(pt.toArray()[0], &t) || !py::wholeNumber(pt.toArray()[1], &w))
            throw HardwareError{QStringLiteral("each point must be [temp, pwm] integers")};
        if (t < 20 || t > 110) throw HardwareError{QStringLiteral("temperature %1°C out of range 20-110").arg(t)};
        if (w < 0 || w > 255) throw HardwareError{QStringLiteral("fan speed %1 out of range 0-255").arg(w)};
        out.append({t, w});
    }
    for (int i = 1; i < out.size(); ++i) {
        if (out[i].first < out[i - 1].first) throw HardwareError{QStringLiteral("temperatures must increase from point to point")};
        if (out[i].second < out[i - 1].second) throw HardwareError{QStringLiteral("fan speed must not decrease as temperature rises")};
    }
    return out;
}

static void writeOrThrow(const QString &rel, const QString &value) {
    const QString err = sysfs::write(rel, value);
    if (!err.isEmpty()) throw HardwareError{QStringLiteral("write failed: ") + err};
}

void setCurve(int fan, const QJsonValue &points, bool enable) {
    const auto d = dir();
    if (!d) throw HardwareError{QStringLiteral("custom fan curves not supported")};
    if (fan != 1 && fan != 2) throw HardwareError{QStringLiteral("unknown fan %1").arg(fan)};
    const auto pts = validate(points);
    for (int i = 0; i < pts.size(); ++i) {
        writeOrThrow(curveFile(*d, fan, i + 1, "temp"), QString::number(pts[i].first));
        writeOrThrow(curveFile(*d, fan, i + 1, "pwm"), QString::number(pts[i].second));
    }
    if (enable) writeOrThrow(QStringLiteral("%1/pwm%2_enable").arg(*d).arg(fan), QStringLiteral("1"));
}

void setMode(int fan, bool custom) {
    const auto d = dir();
    if (!d || (fan != 1 && fan != 2)) throw HardwareError{QStringLiteral("fan not supported")};
    writeOrThrow(QStringLiteral("%1/pwm%2_enable").arg(*d).arg(fan), custom ? QStringLiteral("1") : QStringLiteral("2"));
}

void reset(int fan) {
    const auto d = dir();
    if (!d || (fan != 1 && fan != 2)) throw HardwareError{QStringLiteral("fan not supported")};
    writeOrThrow(QStringLiteral("%1/pwm%2_enable").arg(*d).arg(fan), QStringLiteral("3"));
    writeOrThrow(QStringLiteral("%1/pwm%2_enable").arg(*d).arg(fan), QStringLiteral("2"));
}

}  // namespace fans

namespace fanMode {

static QString mode() {
    const QString m = config::get().value(QStringLiteral("fan_mode")).toString(QStringLiteral("default"));
    static const QStringList modes{"default", "stability", "performance", "custom"};
    return modes.contains(m) ? m : QStringLiteral("default");
}

QJsonObject state() {
    const QString m = mode();
    QString by = QStringLiteral("default");
    if (m == QLatin1String("stability") || m == QLatin1String("performance")) by = m;
    else if (m == QLatin1String("custom") && !config::get().value(QStringLiteral("fan_custom")).toObject().isEmpty()) by = m;
    return {{"mode", m}, {"controlled_by", by}, {"stability_curve", presets()["stability"]}};
}

// Hand edits on the Fans page become the "custom" fan mode, and stick.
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
