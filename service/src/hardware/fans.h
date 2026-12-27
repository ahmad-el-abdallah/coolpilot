#pragma once
// Fan curves: eight points per fan, in the ASUS driver's hwmon files.
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>

namespace fans {
bool available();
QJsonObject presets();
// A fan spec says what each fan does, as profiles and the fan mode keep it: {"1": {custom, points}, "2": ...}
QJsonObject currentSpec();
QJsonObject bothOnCurve(const QJsonValue &points);
QJsonObject readAll();                                           // {available, fans, presets}
QJsonArray checkPoints(const QJsonValue &points);                 // the points as whole numbers in range, or throws HardwareError
void setCurve(int fan, const QJsonValue &points, bool enable);   // throws HardwareError
void setMode(int fan, bool custom);
void reset(int fan);
}  // namespace fans
