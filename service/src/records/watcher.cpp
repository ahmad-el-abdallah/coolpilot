#include "records/watcher.h"

#include <QDateTime>
#include <QLocale>

#include <cmath>

namespace watch {

namespace {
constexpr int SUSTAIN = 3;           // readings in a row above the CPU threshold (~6 s) before alerting
constexpr int BATTERY_CRITICAL = 10; // the second warning if the battery keeps draining after the main alert
constexpr double HOT_COOLDOWN = 600; // seconds before another "too hot"
} // namespace

QList<Alert> Watcher::check(const Reading &r, double now, const Rules &rules) {
    QList<Alert> fired;
    const auto on = [&](bool item) { return rules.all && item; };

    // CPU too hot: a few readings in a row, then not again until it cooled down 5 °C
    if (r.cpuTemp) {
        const double temp = *r.cpuTemp;
        const double limit = rules.cpuLimit;
        m_hotRun = temp >= limit ? m_hotRun + 1 : 0;
        if (temp < limit - 5) m_hotArmed = true;
        if (on(rules.cpuHot) && m_hotRun >= SUSTAIN && m_hotArmed && now - m_lastHot >= HOT_COOLDOWN) {
            m_hotArmed = false;
            m_lastHot = now;
            fired.append({QStringLiteral("cpu_hot"),
                          QStringLiteral("CPU is very hot: %1°C").arg(static_cast<qint64>(std::nearbyint(temp))),
                          QStringLiteral("Put the laptop on a hard, flat surface and let it cool down. Stability mode "
                                         "or Silent mode lower the heat."),
                          true, now});
        }
    }

    // Battery low: stays on screen until dismissed, once per discharge at the chosen level, plus one final warning at
    // 10 % or less if the laptop is still unplugged. Re-arms when the charger is plugged in, or the level climbs 3 %
    // above the limit.
    if (r.batteryPercent) {
        const qint64 pct = *r.batteryPercent;
        const int limit = rules.batteryLimit;
        if (r.onAc || pct > limit + 3) m_batteryArmed = true;
        if (r.onAc || pct > BATTERY_CRITICAL + 3) m_batteryCriticalArmed = true;
        if (!r.onAc && on(rules.batteryLow)) {
            if (pct <= limit && m_batteryArmed) {
                m_batteryArmed = false;
                if (pct <= BATTERY_CRITICAL) m_batteryCriticalArmed = false;
                fired.append({QStringLiteral("battery_low"), QStringLiteral("Battery low: %1%").arg(pct),
                              QStringLiteral("Plug in the charger soon. Silent mode saves power until then."), true,
                              now});
            } else if (pct <= BATTERY_CRITICAL && m_batteryCriticalArmed) {
                m_batteryCriticalArmed = false;
                fired.append({QStringLiteral("battery_low"), QStringLiteral("Battery critically low: %1%").arg(pct),
                              QStringLiteral("Plug in the charger now before the laptop shuts down."), true, now});
            }
        }
    }

    // Stability mode on -> off (not at startup)
    if (m_stability && !r.stabilityOn && on(rules.stabilityOff))
        fired.append({QStringLiteral("stability_off"), QStringLiteral("Stability mode is off"),
                      QStringLiteral("The freeze protection isn't active any more. Turn it back on from CoolPilot or "
                                     "with: coolpilot stability on"),
                      false, now});
    m_stability = r.stabilityOn;
    return fired;
}

std::optional<Alert> crashAlert(const QString &boot, double end, double now, bool switchedOn,
                                const QString &alertedBoot, const QString &seenBoot) {
    if (!switchedOn || now - end > 86400) return std::nullopt;
    if (boot == alertedBoot || boot == seenBoot) return std::nullopt;
    const QString when = QLocale::c().toString(QDateTime::fromSecsSinceEpoch(static_cast<qint64>(end)),
                                               QStringLiteral("HH:mm 'on' MMM dd"));
    return Alert{QStringLiteral("crash"), QStringLiteral("The laptop froze or restarted"),
                 QStringLiteral("It stopped unexpectedly at %1. Open CoolPilot → History to see what the black box "
                                "recorded in its last 2 minutes.")
                     .arg(when),
                 true, now};
}

} // namespace watch
