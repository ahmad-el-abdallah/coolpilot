#pragma once
// The repair report: crashes, sessions, stress tests and the hardware, for the service center.
#include <QJsonArray>
#include <QJsonObject>
#include <QString>

namespace repairReport {

QJsonObject build(int days);                              // throws Failure for another window than 14, 30 or 90 days
QJsonArray setExcluded(const QString &boot, bool excluded);
QJsonObject saveSymptoms(const QString &text);

}  // namespace repairReport
