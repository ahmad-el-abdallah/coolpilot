#pragma once
// This laptop: its name and state (/api/system), the warranty the owner typed in, the cheap status the bar polls, services that would
// undo the changes, and the repair report.
#include <QJsonObject>
#include <QString>

namespace systemInfo {

QJsonObject info();
QJsonObject setWarranty(const QJsonObject &body);        // throws Failure
QJsonObject status(bool withCrash);                       // what the bar polls: sysfs only, never asks the NVIDIA GPU
bool gpuModeAvailable();                                  // an integrated and a dedicated GPU, and a desktop user to configure

}  // namespace systemInfo

namespace repairReport {

QJsonObject build(int days);                              // throws Failure for another window than 14, 30 or 90 days
QJsonArray setExcluded(const QString &boot, bool excluded);
QJsonObject saveSymptoms(const QString &text);

}  // namespace repairReport
