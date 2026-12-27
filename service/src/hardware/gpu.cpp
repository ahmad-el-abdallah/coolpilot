#include "hardware/gpu.h"

#include "base/jsonutil.h"
#include "base/tools.h"
#include "hardware/sysfs.h"

#include <QElapsedTimer>

namespace gpu {

namespace {

const char *const FIELDS = "name,temperature.gpu,power.draw,clocks.gr,clocks.mem,utilization.gpu,memory.used,memory."
                           "total,pstate,driver_version";

std::optional<QString> pciDevice() {
    for (const QString &d : sysfs::glob(QStringLiteral("sys/bus/pci/devices/*"))) {
        const auto vendor = sysfs::read(d + QStringLiteral("/vendor"));
        const auto cls = sysfs::read(d + QStringLiteral("/class"));
        if (vendor && cls && *vendor == QLatin1String("0x10de") && cls->startsWith(QLatin1String("0x03"))) return d;
    }
    return std::nullopt;
}

QJsonValue number(const QString &s) {
    bool ok = false;
    const double d = s.toDouble(&ok);
    return ok ? QJsonValue(d) : QJsonValue(QJsonValue::Null);
}

} // namespace

std::optional<QString> powerState() {
    const auto d = pciDevice();
    return d ? sysfs::read(*d + QStringLiteral("/power/runtime_status")) : std::nullopt;
}

// Skips nvidia-smi while the GPU is runtime-suspended: asking it would wake the card up.
QJsonObject snapshot() {
    const auto state = powerState();
    QJsonObject out{{"present", state.has_value()}, {"state", json::orNull(state)}};
    if ((state && *state == QLatin1String("suspended")) || !tools::onPath(QStringLiteral("nvidia-smi"))) return out;
    const auto answer = tools::runSeparate(
        QStringLiteral("nvidia-smi"),
        {QStringLiteral("--query-gpu=") + QLatin1String(FIELDS), QStringLiteral("--format=csv,noheader,nounits")},
        3000);
    if (!answer) {
        out["error"] = QStringLiteral("nvidia-smi failed");
        return out;
    }
    QStringList vals = answer->out.trimmed().split(QLatin1Char(','));
    for (QString &v : vals) v = v.trimmed();
    if (answer->exitCode == 0 && vals.size() == 10) {
        out["name"] = vals[0];
        out["temp"] = number(vals[1]);
        out["watts"] = number(vals[2]);
        out["mhz"] = number(vals[3]);
        out["mem_mhz"] = number(vals[4]);
        out["usage"] = number(vals[5]);
        out["vram_used"] = number(vals[6]);
        out["vram_total"] = number(vals[7]);
        out["pstate"] = vals[8];
        out["driver"] = vals[9];
    }
    return out;
}

QJsonValue recentTemp() {
    static QElapsedTimer asked;
    static QJsonValue temp;
    const auto state = powerState();
    if (!state || *state == QLatin1String("suspended")) {
        asked.invalidate();
        return QJsonValue::Null;
    }
    if (!asked.isValid() || asked.hasExpired(30000)) {
        temp = json::orNull(snapshot()["temp"]);
        asked.start();
    }
    return temp;
}

} // namespace gpu
