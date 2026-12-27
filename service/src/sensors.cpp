#include "hardware.h"

#include "pyformat.h"
#include "sysfs.h"

#include <QDateTime>
#include <QJsonArray>
#include <QThread>
#include <cmath>
#include <optional>

namespace {

QJsonValue num(const std::optional<double> &v) { return v ? QJsonValue(*v) : QJsonValue(QJsonValue::Null); }

std::optional<double> readMilli(const QString &rel) {
    const auto v = sysfs::readInt(rel);
    return v ? std::optional<double>(py::round(static_cast<double>(*v) / 1000, 1)) : std::nullopt;
}

struct Stat { qint64 idle = 0, total = 0; };
std::optional<Stat> g_prevStat;

std::optional<double> cpuUsage() {
    const auto text = sysfs::read(QStringLiteral("proc/stat"));
    if (!text || text->isEmpty()) return std::nullopt;
    const QStringList parts = text->split(QLatin1Char('\n')).first().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    Stat now;
    for (int i = 1; i < parts.size(); ++i) now.total += parts[i].toLongLong();
    if (parts.size() > 5) now.idle = parts[4].toLongLong() + parts[5].toLongLong();
    const auto prev = g_prevStat;
    g_prevStat = now;
    if (!prev || now.total == prev->total) return std::nullopt;
    return py::round(100.0 * (1.0 - static_cast<double>(now.idle - prev->idle) / static_cast<double>(now.total - prev->total)), 1);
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
    for (const qint64 f : freqs) { sum += static_cast<double>(f); max = std::max(max, f); }
    return {{"avg", std::nearbyint(sum / static_cast<double>(freqs.size()) / 1000)}, {"max", std::nearbyint(static_cast<double>(max) / 1000)}};
}

QJsonObject meminfo() {
    qint64 total = 0, avail = 0;
    for (const QString &line : sysfs::read(QStringLiteral("proc/meminfo")).value_or(QString()).split(QLatin1Char('\n'))) {
        const int colon = line.indexOf(QLatin1Char(':'));
        if (colon < 0) continue;
        const QString key = line.left(colon);
        const QStringList val = line.mid(colon + 1).split(QLatin1Char(' '), Qt::SkipEmptyParts);
        if (val.isEmpty()) continue;
        if (key == QLatin1String("MemTotal")) total = val.first().toLongLong();
        else if (key == QLatin1String("MemAvailable")) avail = val.first().toLongLong();
    }
    if (!total) return {{"used_gb", QJsonValue::Null}, {"total_gb", QJsonValue::Null}};
    return {{"used_gb", py::round(static_cast<double>(total - avail) / 1048576, 1)}, {"total_gb", py::round(static_cast<double>(total) / 1048576, 1)}};
}

QJsonValue batteryHealth(const QString &bat) {
    const auto full = sysfs::readInt(bat + QStringLiteral("/energy_full")).value_or(0) ? sysfs::readInt(bat + QStringLiteral("/energy_full")) : sysfs::readInt(bat + QStringLiteral("/charge_full"));
    const auto design = sysfs::readInt(bat + QStringLiteral("/energy_full_design")).value_or(0) ? sysfs::readInt(bat + QStringLiteral("/energy_full_design")) : sysfs::readInt(bat + QStringLiteral("/charge_full_design"));
    if (full && design && *full && *design) return py::round(100.0 * static_cast<double>(*full) / static_cast<double>(*design), 1);
    return QJsonValue(QJsonValue::Null);
}

}  // namespace

namespace sensors {

std::optional<double> readMilli(const QString &rel) { return ::readMilli(rel); }

QJsonObject cpuMhz() { return ::cpuMhz(); }

std::pair<std::optional<qint64>, std::optional<qint64>> batteryVoltPower(const QString &bat) {
    const auto volt = sysfs::readInt(bat + QStringLiteral("/voltage_now"));
    auto power = sysfs::readInt(bat + QStringLiteral("/power_now"));
    if (!power || !*power) {
        const auto cur = sysfs::readInt(bat + QStringLiteral("/current_now"));
        power = (cur && *cur && volt && *volt) ? std::optional<qint64>(*cur * *volt / 1000000) : std::nullopt;
    }
    return {volt, power};
}

QJsonObject snapshot() {
    const QString bat = sysfs::battery().value_or(QStringLiteral("sys/class/power_supply/none"));
    std::optional<QString> cpu;
    for (const char *driver : {"k10temp", "zenpower", "coretemp"}) {
        cpu = sysfs::findHwmon(QString::fromLatin1(driver));
        if (cpu) break;
    }
    const auto nvme = sysfs::findHwmon(QStringLiteral("nvme"));
    const auto asus = sysfs::findHwmon(QStringLiteral("asus"));

    const auto [volt, power] = sensors::batteryVoltPower(bat);

    QJsonArray load;
    const QStringList l = sysfs::read(QStringLiteral("proc/loadavg")).value_or(QStringLiteral("0 0 0")).split(QLatin1Char(' '), Qt::SkipEmptyParts);
    for (int i = 0; i < 3 && i < l.size(); ++i) load.append(l[i].toDouble());

    QJsonArray ramTemps;
    for (const QString &d : sysfs::findAllHwmon(QStringLiteral("spd5118"))) ramTemps.append(num(readMilli(d + QStringLiteral("/temp1_input"))));

    QJsonArray fanSpeeds;
    if (asus)
        for (int i : {1, 2}) {
            const auto v = sysfs::readInt(*asus + QStringLiteral("/fan%1_input").arg(i));
            fanSpeeds.append(v ? QJsonValue(*v) : QJsonValue(QJsonValue::Null));
        }

    const QJsonObject mhz = cpuMhz();
    QJsonObject ram{{"temps", ramTemps}};
    const QJsonObject mem = meminfo();
    for (auto it = mem.begin(); it != mem.end(); ++it) ram.insert(it.key(), it.value());

    const auto status = sysfs::read(bat + QStringLiteral("/status"));
    const auto capacity = sysfs::readInt(bat + QStringLiteral("/capacity"));
    const auto profile = sysfs::read(QStringLiteral("sys/firmware/acpi/platform_profile"));

    return {
        {"time", static_cast<double>(QDateTime::currentMSecsSinceEpoch()) / 1000.0},
        {"cpu", QJsonObject{
                    {"temp", cpu ? num(readMilli(*cpu + QStringLiteral("/temp1_input"))) : QJsonValue(QJsonValue::Null)},
                    {"mhz", mhz["avg"]}, {"mhz_max", mhz["max"]},
                    {"usage", num(cpuUsage())}, {"load", load}, {"cores", QThread::idealThreadCount()}}},
        {"ram", ram},
        {"ssd", QJsonObject{{"temp", nvme ? num(readMilli(*nvme + QStringLiteral("/temp1_input"))) : QJsonValue(QJsonValue::Null)}}},
        {"fans", fanSpeeds},
        {"battery", QJsonObject{
                        {"percent", capacity ? QJsonValue(*capacity) : QJsonValue(QJsonValue::Null)},
                        {"status", status ? QJsonValue(*status) : QJsonValue(QJsonValue::Null)},
                        {"volts", volt && *volt ? QJsonValue(py::round(static_cast<double>(*volt) / 1e6, 2)) : QJsonValue(QJsonValue::Null)},
                        {"watts", power && *power ? QJsonValue(py::round(static_cast<double>(*power) / 1e6, 1)) : QJsonValue(QJsonValue::Null)},
                        {"ac", sysfs::onAc()},
                        {"health", batteryHealth(bat)}}},
        {"gpu", gpu::snapshot()},
        {"profile", profile ? QJsonValue(*profile) : QJsonValue(QJsonValue::Null)},
    };
}

}  // namespace sensors
