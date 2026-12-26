#pragma once
// Readings and the hardware that is more than one setting: sensors, the NVIDIA GPU, fan curves, keyboard lighting.
#include <QJsonArray>
#include <QJsonObject>
#include <QString>

namespace gpu {
std::optional<QString> powerState();
QJsonObject snapshot();
}  // namespace gpu

namespace sensors {
QJsonObject snapshot();
}  // namespace sensors

struct HardwareError {
    QString message;
};

namespace fans {
bool available();
QJsonObject presetsObject();
QJsonObject readAll();                                           // {available, fans, presets}
QJsonArray checkPoints(const QJsonValue &points);                 // the points as whole numbers in range, or throws HardwareError
void setCurve(int fan, const QJsonValue &points, bool enable);   // throws HardwareError
void setMode(int fan, bool custom);
void reset(int fan);
}  // namespace fans

namespace keyboard {
bool available();
QJsonObject enforce();                                                          // put the saved colours back (boot, resume)
QJsonObject checkSaved(const QJsonValue &saved);                                 // a saved setup from a backup, or throws HardwareError
QJsonObject state();
void set(const QString &mode, const QJsonArray &rgb, const QJsonValue &speed);  // throws HardwareError
}  // namespace keyboard
