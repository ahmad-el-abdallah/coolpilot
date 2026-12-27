#pragma once
// Readings: temperatures, fan speeds, clocks, CPU use, the battery.
#include <QJsonArray>
#include <QJsonObject>

#include <optional>

namespace sensors {
QJsonObject snapshot();
std::optional<double> cpuTemp();
QJsonArray fanSpeeds(); // rpm of the CPU and GPU fan, empty without the ASUS driver
QJsonObject cpuMhz();   // {avg, max}
} // namespace sensors
