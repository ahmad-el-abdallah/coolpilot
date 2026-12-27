#pragma once
// This laptop: its name and state (/api/system), the warranty the owner typed in, the cheap status the bar polls, and services that would
// undo the changes.
#include <QJsonObject>
#include <QString>

namespace systemInfo {

QJsonObject info();
QJsonObject setWarranty(const QJsonObject &body);        // throws Failure
QJsonObject status(bool withCrash);                       // what the bar polls: sysfs only, never asks the NVIDIA GPU

}  // namespace systemInfo
