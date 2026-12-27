#include "system.h"

#include "base/config.h"
#include "base/failure.h"
#include "base/jsonutil.h"
#include "base/pyformat.h"
#include "base/timestamp.h"
#include "base/tools.h"
#include "desktop/device.h"
#include "desktop/gpumode.h"
#include "hardware/fans.h"
#include "hardware/gpu.h"
#include "hardware/sensors.h"
#include "hardware/settings.h"
#include "hardware/sysfs.h"
#include "records/blackbox.h"
#include "records/crashdiag.h"
#include "tuning/chargelimit.h"
#include "tuning/fanmode.h"
#include "tuning/stability.h"

#include <QJsonArray>
#include <QRegularExpression>
#include <QSysInfo>

#include <cmath>

namespace {

QJsonValue read(const char *rel) { return json::orNull(sysfs::read(QString::fromLatin1(rel))); }

// Services that manage the same settings as CoolPilot and would silently undo its changes
const QList<QPair<QString, QString>> CONFLICTS{
    {"asusd", "asusctl daemon - manages performance mode, fan curves and charge limit"},
    {"tlp", "TLP - manages CPU boost, energy preference and charge thresholds"},
    {"auto-cpufreq", "auto-cpufreq - manages CPU boost and frequency"},
    {"tuned", "TuneD - manages CPU and power profiles"},
    {"laptop-mode", "laptop-mode-tools - manages CPU and power settings"}};

QJsonArray runningConflicts() {
    QStringList args{QStringLiteral("is-active")};
    for (const auto &c : CONFLICTS) args << c.first;
    const auto out = tools::run(QStringLiteral("systemctl"), args, 5000);
    QJsonArray result;
    if (!out) return result;
    const QStringList states = out->split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    for (int i = 0; i < CONFLICTS.size() && i < states.size(); ++i)
        if (states[i] == QLatin1String("active"))
            result.append(QJsonObject{{"unit", CONFLICTS[i].first}, {"what", CONFLICTS[i].second}});
    return result;
}

QJsonValue newestCrash() {
    // cached for a minute: the bar asks every few seconds
    static double at = 0;
    static QJsonValue value;
    if (timestamp::now() - at > 60) {
        const QJsonArray crashes = blackbox::crashEvents(5);
        value = crashes.isEmpty() ? QJsonValue(QJsonValue::Null) : crashes.first();
        at = timestamp::now();
    }
    return value;
}

} // namespace

namespace systemInfo {

QJsonObject info() {
    const double uptime = sysfs::read(QStringLiteral("proc/uptime"))
                              .value_or(QStringLiteral("0"))
                              .split(QLatin1Char(' '), Qt::SkipEmptyParts)
                              .value(0, QStringLiteral("0"))
                              .toDouble();
    const QString cpu = device::cpuModel();
    return {{"device", device::name()},
            {"model", read("sys/class/dmi/id/product_name")},
            {"vendor", read("sys/class/dmi/id/sys_vendor")},
            {"serial", read("sys/class/dmi/id/product_serial")},
            {"bios", QJsonObject{{"version", read("sys/class/dmi/id/bios_version")},
                                 {"date", read("sys/class/dmi/id/bios_date")}}},
            {"cpu", json::nullIfEmpty(cpu)},
            {"kernel", QSysInfo::kernelVersion()},
            {"hostname", QSysInfo::machineHostName()},
            {"uptime_min", std::nearbyint(uptime / 60)},
            {"cpu_driver", read("sys/devices/system/cpu/cpu0/cpufreq/scaling_driver")},
            {"governor", read("sys/devices/system/cpu/cpu0/cpufreq/scaling_governor")},
            {"gpu_state", json::orNull(gpu::powerState())},
            {"warranty", json::orNull(config::get()["warranty"])},
            {"conflicts", runningConflicts()},
            {"features", QJsonObject{{"fan_curves", fans::available()},
                                     {"diagnostics", crashdiag::available()},
                                     {"gpu_mode_switch", gpuMode::available()}}}};
}

QJsonObject setWarranty(const QJsonObject &body) {
    if (py::truthy(body["clear"])) {
        config::update({{"warranty", QJsonValue::Null}});
        return info();
    }
    static const QRegularExpression date(QStringLiteral("^\\d{4}-\\d{2}-\\d{2}$"));
    QJsonObject w;
    for (const char *k : {"start", "end"}) {
        const QString key = QLatin1String(k);
        const QString v = (body.contains(key) ? py::str(body[key]) : QString()).trimmed();
        if (!v.isEmpty() && !date.match(v).hasMatch())
            throw Failure{QStringLiteral("%1 must be a date like 2030-12-31").arg(key)};
        w[key] = json::nullIfEmpty(v);
    }
    for (const char *k : {"territory", "note"}) {
        const QString key = QLatin1String(k);
        const QString v = (body.contains(key) ? py::str(body[key]) : QString()).trimmed().left(120);
        w[key] = json::nullIfEmpty(v);
    }
    if (w["end"].isNull()) throw Failure{QStringLiteral("the warranty end date is required")};
    config::update({{"warranty", w}});
    return info();
}

QJsonObject status(bool withCrash) {
    const auto bat = sysfs::battery();
    const QJsonObject last = blackbox::lastSample();
    const QJsonValue newest = withCrash ? newestCrash() : QJsonValue(QJsonValue::Null);
    const QJsonValue seen = config::get()["crash_seen"];

    QJsonArray profiles;
    const Setting *profile = settings::find(QStringLiteral("platform_profile"));
    if (profile && profile->available())
        for (const QString &c : profile->choices()) profiles.append(c);
    const Setting *limit = settings::find(QStringLiteral("charge_limit"));
    const auto capacity = bat ? sysfs::readInt(*bat + QStringLiteral("/capacity")) : std::nullopt;
    const QString gpuState = last["gpu_state"].toString();
    const bool gpuKnown =
        !last["gpu_state"].isNull() && !last["gpu_state"].isUndefined() && gpuState != QLatin1String("suspended");
    const bool news = newest.isObject() && newest.toObject()["boot"] != seen &&
                      timestamp::now() - newest.toObject()["end"].toDouble() < 7 * 86400;
    return {{"device", device::name()},
            {"profile", read("sys/firmware/acpi/platform_profile")},
            {"profiles", profiles},
            {"stability", stability::isOn()},
            {"cpu_temp", json::orNull(sensors::cpuTemp())},
            {"cpu_mhz", sensors::cpuMhz()["avg"]},
            {"gpu_state", json::orNull(gpu::powerState())},
            {"gpu_temp", gpuKnown ? json::orNull(last["gpu_temp"]) : QJsonValue(QJsonValue::Null)},
            {"fans", sensors::fanSpeeds()},
            {"fan_mode", fanMode::mode()},
            {"battery", json::orNull(capacity)},
            {"ac", sysfs::onAc()},
            {"charge_limit", limit && limit->available() ? limit->get() : QJsonValue(QJsonValue::Null)},
            {"full_once", chargeLimit::fullOnceActive().has_value()},
            {"new_crash", news}};
}

} // namespace systemInfo
