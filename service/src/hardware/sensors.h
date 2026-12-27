#pragma once
// Readings: temperatures, fan speeds, clocks, CPU use, the battery.
#include <QJsonArray>
#include <QJsonObject>
#include <QString>

#include <optional>
#include <utility>

namespace sensors {
QJsonObject snapshot();
std::optional<double> readMilli(const QString &rel);    // a temperature file in thousandths, as degrees with one decimal
std::optional<double> cpuTemp();
std::optional<double> ssdTemp();
QJsonArray fanSpeeds();                                 // rpm of the CPU and GPU fan, empty without the ASUS driver
QJsonObject cpuMhz();                                   // {avg, max}
// (µV, µW) of a battery; some report current instead of power
std::pair<std::optional<qint64>, std::optional<qint64>> batteryVoltPower(const QString &bat);

// CPU use in percent between two calls. Each reader keeps its own, so they don't shorten each other's interval.
class CpuUsage {
public:
    std::optional<double> sinceLastCall();   // none on the first call

private:
    struct Ticks { qint64 idle = 0, total = 0; };
    std::optional<Ticks> m_prev;
};
}  // namespace sensors
