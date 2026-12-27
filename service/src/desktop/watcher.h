#pragma once
// What the readings mean for the alerts: CPU too hot, battery low, Stability mode switched off. Pure rules (no files,
// no clock of its own), so each can be tested by feeding it readings: tests/watcher_test.cpp.
#include <QList>
#include <QString>

#include <optional>

namespace watch {

struct Reading {
    std::optional<double> cpuTemp;
    std::optional<qint64> batteryPercent;
    bool onAc = false;
    bool stabilityOn = false;
};

// The settings that matter to the rules (a switch for all alerts, and one for each)
struct Rules {
    bool all = true;
    bool cpuHot = true;
    int cpuLimit = 90;
    bool batteryLow = true;
    int batteryLimit = 20;
    bool stabilityOff = true;
};

struct Alert {
    QString kind, title, body;
    bool critical = false;
    double ts = 0;
};

class Watcher {
public:
    // The alerts these readings raise (`now` in seconds)
    QList<Alert> check(const Reading &reading, double now, const Rules &rules);

private:
    int m_hotRun = 0;
    bool m_hotArmed = true;
    bool m_batteryArmed = true;
    bool m_batteryCriticalArmed = true;
    double m_lastHot = 0;
    bool m_stability = false;
};

} // namespace watch
