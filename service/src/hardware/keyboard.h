#pragma once
// Keyboard lighting: mode, colour and speed. The kernel file is write-only, so what was set is remembered.
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>

namespace keyboard {
bool available();
QJsonObject enforce();                                                          // put the saved colours back (boot, resume)
QJsonObject checkSaved(const QJsonValue &saved);                                 // a saved setup from a backup, or throws HardwareError
QJsonObject state();
void set(const QString &mode, const QJsonArray &rgb, const QJsonValue &speed);  // throws HardwareError
}  // namespace keyboard
