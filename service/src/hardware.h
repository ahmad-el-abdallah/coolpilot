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
QJsonObject readAll();                                           // {available, fans, presets}
void setCurve(int fan, const QJsonValue &points, bool enable);   // throws HardwareError
void setMode(int fan, bool custom);
void reset(int fan);
}  // namespace fans

namespace fanMode {
// What the Fans page shows beside the curves. Who decides (Stability mode) comes with phase 2c.
QJsonObject state();
void rememberCustom();
}  // namespace fanMode

namespace keyboard {
bool available();
QJsonObject state();
void set(const QString &mode, const QJsonArray &rgb, const QJsonValue &speed);  // throws HardwareError
}  // namespace keyboard
