#pragma once
// Desktop alerts: their settings, the recent list, and showing one with the desktop's own notification tools.
#include <QJsonObject>
#include <QString>

namespace alerts {
QJsonObject state();
QJsonObject normalize(const QJsonObject &body);   // throws Failure
QJsonObject update(const QJsonObject &body);      // throws Failure
void clearRecent();
bool isKind(const QString &kind);
bool isOn(const QString &kind);                      // this alert and alerts as a whole are switched on
void watchReading(const QJsonObject &reading);       // one black box reading: raises what it means (CPU hot, battery, Stability off)
QJsonObject test();                                  // show a test alert on every desktop: {sent, via, error?}
void crashHappened(const QJsonObject &event);        // at start: the newest crash event, alerted about once
}  // namespace alerts
