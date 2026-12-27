#include "hardware/sensors.h"

#include "base/jsonutil.h"
#include "base/pyformat.h"
#include "base/timestamp.h"
#include "hardware/gpu.h"
#include "hardware/sysfs.h"

#include <QJsonArray>
#include <QThread>

#include <cmath>
#include <utility>

namespace sensors {

namespace {

QJsonObject memory() {
    const QHash<QString, qint64> mem = sysfs::meminfo();
    const qint64 total = mem.value(QStringLiteral("MemTotal"), 0), avail = mem.value(QStringLiteral("MemAvailable"), 0);
    if (!total) return {{"used_gb", QJsonValue::Null}, {"total_gb", QJsonValue::Null}};
    return {{"used_gb", py::round(static_cast<double>(total - avail) / 1048576, 1)},
            {"total_gb", py::round(static_cast<double>(total) / 1048576, 1)}};
}

QJsonValue batteryHealth(const QString &bat) {
    const auto full = sysfs::readInt(bat + QStringLiteral("/energy_full")).value_or(0)
                          ? sysfs::readInt(bat + QStringLiteral("/energy_full"))
                          : sysfs::readInt(bat + QStringLiteral("/charge_full"));
    const auto design = sysfs::readInt(bat + QStringLiteral("/energy_full_design")).value_or(0)
                            ? sysfs::readInt(bat + QStringLiteral("/energy_full_design"))
                            : sysfs::readInt(bat + QStringLiteral("/charge_full_design"));
    if (full && design && *full && *design)
        return py::round(100.0 * static_cast<double>(*full) / static_cast<double>(*design), 1);
    return QJsonValue(QJsonValue::Null);
}

// A temperature file in thousandths, as degrees with one decimal
std::optional<double> readMilli(const QString &rel) {
    const auto v = sysfs::readInt(rel);
    return v ? std::optional<double>(py::round(static_cast<double>(*v) / 1000, 1)) : std::nullopt;
}

std::optional<double> ssdTemp() {
    const auto dir = sysfs::findHwmon(QStringLiteral("nvme"));
    return dir ? readMilli(*dir + QStringLiteral("/temp1_input")) : std::nullopt;
}

struct Ticks {
    qint64 idle = 0, total = 0;
};

// CPU use in percent since the last call, none on the first one
std::optional<double> cpuUsage() {
    static std::optional<Ticks> before;
    const auto text = sysfs::read(QStringLiteral("proc/stat"));
    if (!text || text->isEmpty()) return std::nullopt;
    const QStringList parts = text->split(QLatin1Char('\n')).first().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    Ticks now;
    for (int i = 1; i < parts.size(); ++i) now.total += parts[i].toLongLong();
    if (parts.size() > 5) now.idle = parts[4].toLongLong() + parts[5].toLongLong();
    const auto prev = std::exchange(before, now);
    if (!prev || now.total == prev->total) return std::nullopt;
    return py::round(
        100.0 * (1.0 - static_cast<double>(now.idle - prev->idle) / static_cast<double>(now.total - prev->total)), 1);
}

// (µV, µW) of a battery; some report current instead of power
std::pair<std::optional<qint64>, std::optional<qint64>> batteryVoltPower(const QString &bat) {
    const auto volt = sysfs::readInt(bat + QStringLiteral("/voltage_now"));
    auto power = sysfs::readInt(bat + QStringLiteral("/power_now"));
    if (!power || !*power) {
        const auto cur = sysfs::readInt(bat + QStringLiteral("/current_now"));
        power = (cur && *cur && volt && *volt) ? std::optional<qint64>(*cur * *volt / 1000000) : std::nullopt;
    }
    return {volt, power};
}

} // namespace

std::optional<double> cpuTemp() {
    for (const char *driver : {"k10temp", "zenpower", "coretemp"})
        if (const auto dir = sysfs::findHwmon(QString::fromLatin1(driver)))
            return readMilli(*dir + QStringLiteral("/temp1_input"));
    return std::nullopt;
}

QJsonArray fanSpeeds() {
    const auto asus = sysfs::findHwmon(QStringLiteral("asus"));
    if (!asus) return {};
    QJsonArray out;
    for (int n : {1, 2}) out.append(json::orNull(sysfs::readInt(*asus + QStringLiteral("/fan%1_input").arg(n))));
    return out;
}

QJsonObject cpuMhz() {
    QList<qint64> freqs;
    for (const QString &p : sysfs::cpuPolicies(QStringLiteral("scaling_cur_freq"))) {
        const auto f = sysfs::readInt(p);
        if (f && *f) freqs << *f;
    }
    if (freqs.isEmpty()) return {{"avg", QJsonValue::Null}, {"max", QJsonValue::Null}};
    double sum = 0;
    qint64 max = 0;
    for (const qint64 f : freqs) {
        sum += static_cast<double>(f);
        max = std::max(max, f);
    }
    return {{"avg", std::nearbyint(sum / static_cast<double>(freqs.size()) / 1000)},
            {"max", std::nearbyint(static_cast<double>(max) / 1000)}};
}

QJsonObject snapshot() {
    const QString bat = sysfs::battery().value_or(QStringLiteral("sys/class/power_supply/none"));
    const auto [volt, power] = batteryVoltPower(bat);

    QJsonArray load;
    const QStringList l = sysfs::read(QStringLiteral("proc/loadavg"))
                              .value_or(QStringLiteral("0 0 0"))
                              .split(QLatin1Char(' '), Qt::SkipEmptyParts);
    for (int i = 0; i < 3 && i < l.size(); ++i) load.append(l[i].toDouble());

    QJsonArray ramTemps;
    for (const QString &d : sysfs::findAllHwmon(QStringLiteral("spd5118")))
        ramTemps.append(json::orNull(readMilli(d + QStringLiteral("/temp1_input"))));

    const QJsonObject mhz = cpuMhz();

    const auto status = sysfs::read(bat + QStringLiteral("/status"));
    const auto capacity = sysfs::readInt(bat + QStringLiteral("/capacity"));
    const auto profile = sysfs::read(QStringLiteral("sys/firmware/acpi/platform_profile"));

    return {
        {"time", timestamp::now()},
        {"cpu", QJsonObject{{"temp", json::orNull(cpuTemp())},
                            {"mhz", mhz["avg"]},
                            {"mhz_max", mhz["max"]},
                            {"usage", json::orNull(cpuUsage())},
                            {"load", load},
                            {"cores", QThread::idealThreadCount()}}},
        {"ram", json::merged({{"temps", ramTemps}}, memory())},
        {"ssd", QJsonObject{{"temp", json::orNull(ssdTemp())}}},
        {"fans", fanSpeeds()},
        {"battery", QJsonObject{{"percent", json::orNull(capacity)},
                                {"status", json::orNull(status)},
                                {"volts", volt && *volt ? QJsonValue(py::round(static_cast<double>(*volt) / 1e6, 2))
                                                        : QJsonValue(QJsonValue::Null)},
                                {"watts", power && *power ? QJsonValue(py::round(static_cast<double>(*power) / 1e6, 1))
                                                          : QJsonValue(QJsonValue::Null)},
                                {"ac", sysfs::onAc()},
                                {"health", batteryHealth(bat)}}},
        {"gpu", gpu::snapshot()},
        {"profile", json::orNull(profile)},
    };
}

} // namespace sensors
