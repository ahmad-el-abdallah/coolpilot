#include "hardware.h"

#include "sysfs.h"

#include <QProcess>
#include <QStandardPaths>

namespace gpu {

static const char *const FIELDS = "name,temperature.gpu,power.draw,clocks.gr,clocks.mem,utilization.gpu,memory.used,memory.total,pstate,driver_version";

static std::optional<QString> pciDevice() {
    for (const QString &d : sysfs::glob(QStringLiteral("sys/bus/pci/devices/*"))) {
        const auto vendor = sysfs::read(d + QStringLiteral("/vendor"));
        const auto cls = sysfs::read(d + QStringLiteral("/class"));
        if (vendor && cls && *vendor == QLatin1String("0x10de") && cls->startsWith(QLatin1String("0x03"))) return d;
    }
    return std::nullopt;
}

std::optional<QString> powerState() {
    const auto d = pciDevice();
    return d ? sysfs::read(*d + QStringLiteral("/power/runtime_status")) : std::nullopt;
}

static QJsonValue number(const QString &s) {
    bool ok = false;
    const double d = s.toDouble(&ok);
    return ok ? QJsonValue(d) : QJsonValue(QJsonValue::Null);
}

// Skips nvidia-smi while the GPU is runtime-suspended: asking it would wake the card up.
QJsonObject snapshot() {
    const auto state = powerState();
    QJsonObject out{{"present", state.has_value()}, {"state", state ? QJsonValue(*state) : QJsonValue(QJsonValue::Null)}};
    const QString smi = QStandardPaths::findExecutable(QStringLiteral("nvidia-smi"));
    if ((state && *state == QLatin1String("suspended")) || smi.isEmpty()) return out;
    QProcess p;
    p.start(smi, {QStringLiteral("--query-gpu=") + QLatin1String(FIELDS), QStringLiteral("--format=csv,noheader,nounits")});
    if (!p.waitForStarted(3000) || !p.waitForFinished(3000)) {
        p.kill();
        p.waitForFinished(500);
        out["error"] = QStringLiteral("nvidia-smi failed");
        return out;
    }
    QStringList vals = QString::fromUtf8(p.readAllStandardOutput()).trimmed().split(QLatin1Char(','));
    for (QString &v : vals) v = v.trimmed();
    if (p.exitCode() == 0 && p.exitStatus() == QProcess::NormalExit && vals.size() == 10) {
        out["name"] = vals[0]; out["temp"] = number(vals[1]); out["watts"] = number(vals[2]); out["mhz"] = number(vals[3]);
        out["mem_mhz"] = number(vals[4]); out["usage"] = number(vals[5]); out["vram_used"] = number(vals[6]);
        out["vram_total"] = number(vals[7]); out["pstate"] = vals[8]; out["driver"] = vals[9];
    }
    return out;
}

}  // namespace gpu
