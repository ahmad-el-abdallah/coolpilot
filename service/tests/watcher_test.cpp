// The alert rules, one reading at a time. (The contract tests watch a whole service; these are the cases that would take minutes there.)
#include "records/watcher.h"

#include <QtTest>

using namespace watch;

class WatcherTest : public QObject {
    Q_OBJECT

    static Reading hot(double t) { Reading r; r.cpuTemp = t; return r; }
    static Reading battery(qint64 pct, bool ac = false) { Reading r; r.batteryPercent = pct; r.onAc = ac; return r; }

private slots:
    void aShortSpikeIsNotAnAlert() {
        Watcher w;
        const Rules rules;
        double now = 1000;
        QCOMPARE(w.check(hot(95), now += 2, rules).size(), 0);
        QCOMPARE(w.check(hot(95), now += 2, rules).size(), 0);
        QCOMPARE(w.check(hot(70), now += 2, rules).size(), 0);   // the run starts again
        QCOMPARE(w.check(hot(95), now += 2, rules).size(), 0);
        QCOMPARE(w.check(hot(95), now += 2, rules).size(), 0);
    }

    void threeHotReadingsRaiseOnceAndRoundTheTemperature() {
        Watcher w;
        const Rules rules;
        double now = 1000;
        w.check(hot(94.5), now += 2, rules);
        w.check(hot(94.5), now += 2, rules);
        const auto fired = w.check(hot(94.5), now += 2, rules);
        QCOMPARE(fired.size(), 1);
        QCOMPARE(fired[0].kind, QStringLiteral("cpu_hot"));
        QCOMPARE(fired[0].title, QStringLiteral("CPU is very hot: 94°C"));   // 94.5 rounds to the even 94, as Python did
        QVERIFY(fired[0].critical);
        for (int i = 0; i < 20; ++i) QCOMPARE(w.check(hot(99), now += 2, rules).size(), 0);   // stays hot: no repeats
    }

    void itRearmsOnlyAfterCoolingFiveDegreesAndTheCooldown() {
        Watcher w;
        const Rules rules;                                          // limit 90
        double now = 1000;
        for (int i = 0; i < 3; ++i) w.check(hot(95), now += 2, rules);
        for (int i = 0; i < 3; ++i) QCOMPARE(w.check(hot(87), now += 2, rules).size(), 0);   // 3 °C cooler: not cool enough
        for (int i = 0; i < 3; ++i) QCOMPARE(w.check(hot(95), now += 2, rules).size(), 0);   // still not armed
        for (int i = 0; i < 2; ++i) w.check(hot(84), now += 2, rules);                       // more than 5 °C below: armed
        for (int i = 0; i < 3; ++i) QCOMPARE(w.check(hot(95), now += 2, rules).size(), 0);   // armed, but inside the ten minutes
        now += 700;
        w.check(hot(84), now += 2, rules);
        w.check(hot(95), now += 2, rules);
        w.check(hot(95), now += 2, rules);
        QCOMPARE(w.check(hot(95), now += 2, rules).size(), 1);
    }

    void aSwitchedOffAlertStillTracksTheHeat() {
        Watcher w;
        Rules rules;
        rules.cpuHot = false;
        double now = 1000;
        for (int i = 0; i < 5; ++i) QCOMPARE(w.check(hot(99), now += 2, rules).size(), 0);
        rules.cpuHot = true;                                       // switched on while hot: the next reading raises it
        QCOMPARE(w.check(hot(99), now += 2, rules).size(), 1);
    }

    void batteryLowOncePerDischargeThenTheFinalWarning() {
        Watcher w;
        const Rules rules;                                         // 20 %
        double now = 1000;
        QCOMPARE(w.check(battery(40), now += 2, rules).size(), 0);
        auto fired = w.check(battery(20), now += 2, rules);
        QCOMPARE(fired.size(), 1);
        QCOMPARE(fired[0].title, QStringLiteral("Battery low: 20%"));
        QCOMPARE(w.check(battery(19), now += 2, rules).size(), 0);
        QCOMPARE(w.check(battery(11), now += 2, rules).size(), 0);
        fired = w.check(battery(10), now += 2, rules);
        QCOMPARE(fired.size(), 1);
        QCOMPARE(fired[0].title, QStringLiteral("Battery critically low: 10%"));
        QCOMPARE(w.check(battery(9), now += 2, rules).size(), 0);
    }

    void noDuplicateWhenItFirstSeesTheBatteryAtTenPercent() {
        Watcher w;
        const Rules rules;
        double now = 1000;
        const auto fired = w.check(battery(8), now += 2, rules);   // already below both levels: one alert, not two
        QCOMPARE(fired.size(), 1);
        QCOMPARE(fired[0].title, QStringLiteral("Battery low: 8%"));
        QCOMPARE(w.check(battery(7), now += 2, rules).size(), 0);
    }

    void thePlugRearmsTheBatteryAlerts() {
        Watcher w;
        const Rules rules;
        double now = 1000;
        QCOMPARE(w.check(battery(15), now += 2, rules).size(), 1);
        QCOMPARE(w.check(battery(14, true), now += 2, rules).size(), 0);   // on the charger: quiet
        QCOMPARE(w.check(battery(13), now += 2, rules).size(), 1);         // unplugged again, still low: a new discharge
    }

    void climbingThreePercentAboveTheLimitRearmsIt() {
        Watcher w;
        const Rules rules;
        double now = 1000;
        QCOMPARE(w.check(battery(20), now += 2, rules).size(), 1);
        QCOMPARE(w.check(battery(23), now += 2, rules).size(), 0);         // 20 + 3 is not above it
        QCOMPARE(w.check(battery(20), now += 2, rules).size(), 0);
        QCOMPARE(w.check(battery(24), now += 2, rules).size(), 0);
        QCOMPARE(w.check(battery(20), now += 2, rules).size(), 1);
    }

    void batteryQuietOnTheChargerAndWhenSwitchedOff() {
        Watcher w;
        Rules rules;
        double now = 1000;
        QCOMPARE(w.check(battery(5, true), now += 2, rules).size(), 0);
        rules.batteryLow = false;
        QCOMPARE(w.check(battery(5), now += 2, rules).size(), 0);
        rules.batteryLow = true;
        rules.all = false;
        QCOMPARE(w.check(battery(5), now += 2, rules).size(), 0);
    }

    void stabilityOffOnlyOnAChangeNotAtStartup() {
        Watcher w;
        const Rules rules;
        double now = 1000;
        Reading off;
        QCOMPARE(w.check(off, now += 2, rules).size(), 0);          // already off when the service started
        Reading on;
        on.stabilityOn = true;
        QCOMPARE(w.check(on, now += 2, rules).size(), 0);
        const auto fired = w.check(off, now += 2, rules);
        QCOMPARE(fired.size(), 1);
        QCOMPARE(fired[0].kind, QStringLiteral("stability_off"));
        QVERIFY(!fired[0].critical);
        QCOMPARE(w.check(off, now += 2, rules).size(), 0);
    }

    void aMissingReadingChangesNothing() {
        Watcher w;
        const Rules rules;
        QCOMPARE(w.check(Reading{}, 1000, rules).size(), 0);
    }

    void aCrashAlertOnceForARecentCrash() {
        const double end = 1'700'000'000, now = end + 3600;
        auto a = crashAlert("b1", end, now, true, QString(), QString());
        QVERIFY(a);
        QCOMPARE(a->title, QStringLiteral("The laptop froze or restarted"));
        QVERIFY(a->critical);
        QVERIFY(!crashAlert("b1", end, now, true, "b1", QString()));        // told already
        QVERIFY(!crashAlert("b1", end, now, true, QString(), "b1"));        // the person saw it in the window
        QVERIFY(!crashAlert("b1", end, now, false, QString(), QString()));  // switched off
        QVERIFY(!crashAlert("b1", end, end + 86401, true, QString(), QString()));   // too old
        QVERIFY(crashAlert("b2", end, now, true, "b1", "b0"));              // another crash
    }
};

QTEST_APPLESS_MAIN(WatcherTest)
#include "watcher_test.moc"
