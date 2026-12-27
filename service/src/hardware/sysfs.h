#pragma once
// The fake-able view of /sys and /proc: every path is relative to COOLPILOT_SYSFS_ROOT (default /).
#include <QHash>
#include <QString>
#include <QStringList>

#include <optional>

namespace sysfs {

void setRoot(const QString &root);
QString abs(const QString &rel);

std::optional<QString> read(const QString &rel);                 // stripped, none if it can't be read
std::optional<qint64> readInt(const QString &rel);
// Writes `value`. Returns an empty string when it worked, otherwise the system's words for what went wrong.
QString write(const QString &rel, const QString &value);
bool exists(const QString &rel);
QStringList glob(const QString &pattern);                       // relative paths, sorted

QStringList cpuPolicies(const QString &file);
std::optional<QString> findHwmon(const QString &name);
QStringList findAllHwmon(const QString &name);
// First power supply of this type ("Battery" or "Mains"), preferring one that has the `want` file
std::optional<QString> powerSupply(const QString &kind, const QString &want = {});
std::optional<QString> battery();
bool onAc();
std::optional<QString> firstBacklight();
std::optional<QString> kbdBacklightDir();

qint64 numberAfterColon(const QString &line);        // of a line such as "MemTotal:  16384 kB", 0 without a number
QHash<QString, qint64> meminfo();                    // /proc/meminfo in kB

}  // namespace sysfs
