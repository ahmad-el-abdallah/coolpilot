#pragma once
// The fan mode that sticks: the firmware reloads its own curves on every power mode change, this puts the chosen ones back.
#include <QJsonObject>
#include <QJsonValue>
#include <QString>

namespace fanMode {
bool isMode(const QJsonValue &v);
QString mode();
QJsonObject enforce();                          // put the chosen fan mode back (the firmware just reloaded its own curves)
QJsonObject setMode(const QString &mode);       // throws Failure
QJsonObject state();
void rememberCustom();
}  // namespace fanMode
