#pragma once
// Desktop alerts: their settings, the recent list, and showing one with the desktop's own notification tools.
#include <QJsonObject>
#include <QString>

namespace alerts {
QJsonObject state();
QJsonObject normalize(const QJsonObject &body); // throws Failure
QJsonObject update(const QJsonObject &body);    // throws Failure
void clearRecent();
bool isKind(const QString &kind);
void startWatcher(double everySeconds); // raises the alerts: CPU hot, battery low, Stability off
QJsonObject test();                     // show a test alert on every desktop: {sent, via, error?}
} // namespace alerts
