#pragma once
// Touchpad and mouse sensitivity, the way each desktop keeps it.
#include <QJsonObject>
#include <QJsonValue>
#include <QString>

namespace pointer {
QJsonObject describe();
QJsonObject set(const QString &kind, double value);   // throws Failure
QJsonObject inputLua();
QJsonObject setInputLua(const QJsonValue &content);   // throws Failure
}  // namespace pointer
