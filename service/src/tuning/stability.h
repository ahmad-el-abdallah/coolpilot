#pragma once
// Stability mode: the protections against the freezes, and what to restore when it is turned off.
#include <QJsonObject>
#include <QString>

#include <optional>

namespace stability {
extern const QString FILE;
bool isOn();
bool isKey(const QString &key);                 // a setting that Stability mode manages
QJsonObject settingsConfig();
QJsonObject profile();
QJsonObject storedConfig();
QJsonObject turnOn();
QJsonObject turnOff();
QJsonObject update(const QJsonObject &items, const QJsonObject &fans);               // throws Failure
QJsonObject reset(const std::optional<QString> &key);                                // throws Failure
QJsonObject setSection(const QString &section, const QString &mode);                 // throws Failure
void setBoot(bool enabled);
QJsonObject state();
}  // namespace stability
