#include "hardware/fans.h"

#include "base/failure.h"
#include "base/pyformat.h"
#include "hardware/sysfs.h"

#include <QJsonArray>

namespace {

constexpr int POINTS = 8;

QJsonArray curve(std::initializer_list<std::pair<int, int>> pts) {
    QJsonArray a;
    for (const auto &p : pts) a.append(QJsonArray{p.first, p.second});
    return a;
}

QString label(int fan) { return fan == 1 ? QStringLiteral("CPU fan") : QStringLiteral("GPU fan"); }

std::optional<QString> dir() { return sysfs::findHwmon(QStringLiteral("asus_custom_fan_curve")); }

QString curveFile(const QString &d, int fan, int i, const char *what) {
    return QStringLiteral("%1/pwm%2_auto_point%3_%4").arg(d).arg(fan).arg(i).arg(QLatin1String(what));
}

} // namespace

namespace fans {

namespace {

QList<QPair<qint64, qint64>> validate(const QJsonValue &points) {
    if (!points.isArray() || points.toArray().size() != POINTS)
        throw HardwareError{QStringLiteral("curve needs exactly %1 points").arg(POINTS)};
    QList<QPair<qint64, qint64>> out;
    for (const QJsonValue &pt : points.toArray()) {
        qint64 t = 0, w = 0;
        if (!pt.isArray() || pt.toArray().size() != 2 || !py::wholeNumber(pt.toArray()[0], &t) ||
            !py::wholeNumber(pt.toArray()[1], &w))
            throw HardwareError{QStringLiteral("each point must be [temp, pwm] integers")};
        if (t < 20 || t > 110) throw HardwareError{QStringLiteral("temperature %1°C out of range 20-110").arg(t)};
        if (w < 0 || w > 255) throw HardwareError{QStringLiteral("fan speed %1 out of range 0-255").arg(w)};
        out.append({t, w});
    }
    for (int i = 1; i < out.size(); ++i) {
        if (out[i].first < out[i - 1].first)
            throw HardwareError{QStringLiteral("temperatures must increase from point to point")};
        if (out[i].second < out[i - 1].second)
            throw HardwareError{QStringLiteral("fan speed must not decrease as temperature rises")};
    }
    return out;
}

void writeOrThrow(const QString &rel, const QString &value) {
    const QString err = sysfs::write(rel, value);
    if (!err.isEmpty()) throw HardwareError{QStringLiteral("write failed: ") + err};
}

} // namespace

bool available() { return dir().has_value(); }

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
        list.append(QJsonObject{{"fan", n},
                                {"label", label(n)},
                                {"custom", sysfs::readInt(QStringLiteral("%1/pwm%2_enable").arg(*d).arg(n)) == 1},
                                {"points", pts}});
    }
    return {{"available", true}, {"fans", list}, {"presets", presets()}};
}

QJsonArray checkPoints(const QJsonValue &points) {
    QJsonArray out;
    for (const auto &p : validate(points)) out.append(QJsonArray{p.first, p.second});
    return out;
}

QJsonObject currentSpec() {
    QJsonObject spec;
    for (const QJsonValue &v : readAll()["fans"].toArray()) {
        const QJsonObject fan = v.toObject();
        spec.insert(QString::number(fan["fan"].toInt()),
                    QJsonObject{{"custom", fan["custom"]}, {"points", fan["points"]}});
    }
    return spec;
}

QJsonObject bothOnCurve(const QJsonValue &points) {
    const QJsonObject fan{{"custom", true}, {"points", points}};
    return {{"1", fan}, {"2", fan}};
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
    writeOrThrow(QStringLiteral("%1/pwm%2_enable").arg(*d).arg(fan),
                 custom ? QStringLiteral("1") : QStringLiteral("2"));
}

void reset(int fan) {
    const auto d = dir();
    if (!d || (fan != 1 && fan != 2)) throw HardwareError{QStringLiteral("fan not supported")};
    writeOrThrow(QStringLiteral("%1/pwm%2_enable").arg(*d).arg(fan), QStringLiteral("3"));
    writeOrThrow(QStringLiteral("%1/pwm%2_enable").arg(*d).arg(fan), QStringLiteral("2"));
}

} // namespace fans
