#pragma once
// Everything CoolPilot keeps as one JSON file: writing it, checking it, putting parts of it back.
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>

namespace backup {
QJsonObject exportAll();
QJsonObject inspect(const QJsonValue &data);                               // throws Failure
QJsonObject restore(const QJsonValue &data, const QJsonArray &parts);      // throws Failure
}  // namespace backup
