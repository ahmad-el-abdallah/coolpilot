#include "records/report.h"

#include "base/config.h"
#include "base/failure.h"
#include "base/jsonutil.h"
#include "base/timestamp.h"
#include "base/tools.h"
#include "desktop/device.h"
#include "hardware/gpu.h"
#include "hardware/sysfs.h"
#include "records/blackbox.h"
#include "records/crashdiag.h"
#include "tuning/stability.h"

#include <QJsonArray>
#include <QRegularExpression>
#include <QSet>
#include <QSysInfo>

#include <cmath>

namespace repairReport {

namespace {

const int DAYS[] = {14, 30, 90};
const QRegularExpression MCE(QStringLiteral("\\[Hardware Error\\]|Machine check events logged|mce: \\["),
                             QRegularExpression::CaseInsensitiveOption);

QJsonValue osName() {
    for (const QString &line :
         sysfs::read(QStringLiteral("etc/os-release")).value_or(QString()).split(QLatin1Char('\n'))) {
        if (!line.startsWith(QLatin1String("PRETTY_NAME="))) continue;
        QString v = line.mid(12);
        while (v.startsWith(QLatin1Char('"'))) v.remove(0, 1);
        while (v.endsWith(QLatin1Char('"'))) v.chop(1);
        return v;
    }
    return QJsonValue(QJsonValue::Null);
}

// Hardware errors the CPU itself reported (MCE), across the kept journal
QJsonObject machineChecks(int days) {
    const auto hits = [](const QString &text) {
        QJsonArray examples;
        int count = 0;
        for (const QString &l : text.split(QLatin1Char('\n')))
            if (MCE.match(l).hasMatch()) {
                if (count++ < 5) examples.append(l);
            }
        return std::pair<int, QJsonArray>{count, examples};
    };
    if (const auto out =
            tools::run(QStringLiteral("journalctl"),
                       {QStringLiteral("-k"), QStringLiteral("--no-pager"), QStringLiteral("-q"), QStringLiteral("-o"),
                        QStringLiteral("short-iso"), QStringLiteral("--since"), QStringLiteral("-%1d").arg(days)},
                       60000)) {
        const auto [count, examples] = hits(*out);
        return {{"checked", true}, {"count", count}, {"examples", examples}};
    }
    // no systemd-journald (e.g. OpenRC): dmesg only holds the current boot's kernel ring buffer, but it is better than
    // nothing
    if (const auto out = tools::run(QStringLiteral("dmesg"), {}, 15000)) {
        const auto [count, examples] = hits(*out);
        return {{"checked", true}, {"count", count}, {"examples", examples}, {"current_boot_only", true}};
    }
    return {{"checked", false}, {"count", 0}, {"examples", QJsonArray()}};
}

// The crash tests run with ~/crashdiag, and whether each one ended in a crash
QJsonArray tests(const QJsonArray &crashes) {
    QList<double> ends;
    for (const QJsonValue &c : crashes) ends.append(c.toObject()["end"].toDouble());
    QStringList lines;
    for (const QJsonValue &l : crashdiag::results()) lines << l.toString();
    const QString survived = lines.join(QLatin1Char(' '));
    const QStringList known = crashdiag::testNames();
    QJsonArray out;
    for (const QJsonValue &v : crashdiag::logs()) {
        const QJsonObject lg = v.toObject();
        const QString test = lg["test"].toString(), name = lg["name"].toString();
        if (!known.contains(test)) continue; // e.g. logs from older versions
        const QDate d = QDate::fromString(name.left(8), QStringLiteral("yyyyMMdd"));
        const QTime t = QTime::fromString(name.mid(9, 6), QStringLiteral("HHmmss"));
        if (!d.isValid() || !t.isValid()) continue;
        const double start = timestamp::local(d, t);
        double end = start;
        if (lg["last"].isString()) {
            const QStringList parts = lg["last"].toString().split(QLatin1Char(':'));
            bool a = false, b = false, c = false;
            const int h = static_cast<int>(parts.value(0).toDouble(&a)),
                      m = static_cast<int>(parts.value(1).toDouble(&b)),
                      s = static_cast<int>(parts.value(2).toDouble(&c));
            if (parts.size() == 3 && a && b && c && h >= 0 && h < 24 && m >= 0 && m < 60 && s >= 0 && s < 60) {
                end = timestamp::local(d, QTime(h, m, s));
                if (end < start) end = timestamp::local(d.addDays(1), QTime(h, m, s));
            }
        }
        bool crashed = false;
        for (const double e : ends) crashed = crashed || std::fabs(e - end) < 180;
        out.append(QJsonObject{{"test", test},
                               {"start", start},
                               {"end", end},
                               {"seconds", std::nearbyint(end - start)},
                               {"marks", lg["marks"]},
                               {"result", crashed                   ? QStringLiteral("crashed")
                                          : survived.contains(test) ? QStringLiteral("survived")
                                                                    : QStringLiteral("stopped")}});
    }
    return out;
}

} // namespace

QJsonObject build(int days) {
    if (!(days == DAYS[0] || days == DAYS[1] || days == DAYS[2]))
        throw Failure{QStringLiteral("days must be one of (14, 30, 90)")};
    const double t = timestamp::now(), since = t - days * 86400.0;
    const auto r = [](const char *f) {
        return json::orNull(sysfs::read(QStringLiteral("sys/class/dmi/id/") + QLatin1String(f)));
    };
    const QJsonObject cfg = config::get();
    QSet<QString> excludedIds; // sessions the owner marked as intentional power-offs (held the power button, etc.)
    for (const QJsonValue &v : cfg["report_excluded"].toArray()) excludedIds.insert(v.toString());

    QJsonArray finished, crashes, excluded;
    for (const QJsonValue &v : crashdiag::crashHistory(200)) {
        const QJsonObject b = v.toObject();
        const QString ending = b["ending"].toString();
        if (b["start"].toDouble() >= since && (ending == QLatin1String("clean") || ending == QLatin1String("crash")))
            finished.append(b);
    }
    for (const QJsonValue &v : blackbox::crashEvents(200)) {
        const QJsonObject c = v.toObject();
        if (c["start"].toDouble() < since) continue;
        (excludedIds.contains(c["boot"].toString()) ? excluded : crashes).append(c);
    }
    int crashed = 0, recorded = 0;
    for (const QJsonValue &v : finished) {
        const QJsonObject b = v.toObject();
        if (b["ending"].toString() == QLatin1String("crash") && !excludedIds.contains(b["boot_id"].toString()))
            ++crashed;
    }
    QJsonValue first = QJsonValue::Null, last = QJsonValue::Null;
    for (const QJsonValue &v : crashes) {
        const QJsonObject c = v.toObject();
        if (c["recorded"].toBool()) ++recorded;
        const double e = c["end"].toDouble();
        if (first.isNull() || e < first.toDouble()) first = e;
        if (last.isNull() || e > last.toDouble()) last = e;
    }
    QJsonArray excludedList;
    for (const QJsonValue &v : excluded) {
        const QJsonObject c = v.toObject();
        excludedList.append(QJsonObject{{"boot", c["boot"]}, {"end", c["end"]}, {"minutes", c["minutes"]}});
    }
    const QString cpu = device::cpuModel();
    const QJsonValue gpuName = gpu::snapshot()["name"];
    const QJsonValue oldest = blackbox::status()["oldest"];
    const auto bios = [&](const char *f) {
        return sysfs::read(QStringLiteral("sys/class/dmi/id/") + QLatin1String(f)).value_or(QStringLiteral("?"));
    };
    return {{"generated", t},
            {"window_days", days},
            {"device", QJsonObject{{"name", device::name()},
                                   {"vendor", r("sys_vendor")},
                                   {"model", r("product_name")},
                                   {"serial", r("product_serial")},
                                   {"bios", QStringLiteral("%1 (%2)").arg(bios("bios_version"), bios("bios_date"))},
                                   {"cpu", json::nullIfEmpty(cpu)},
                                   {"gpu", json::orNull(gpuName)},
                                   {"os", osName()},
                                   {"kernel", QSysInfo::kernelVersion()}}},
            {"warranty", json::orNull(cfg["warranty"])},
            {"symptoms", cfg["report_symptoms"].isString() ? cfg["report_symptoms"] : QJsonValue(QString())},
            {"summary", QJsonObject{{"sessions", static_cast<int>(finished.size())},
                                    {"crashes", crashed},
                                    {"excluded", static_cast<int>(excluded.size())},
                                    {"first_crash", first},
                                    {"last_crash", last},
                                    {"recorded_crashes", recorded},
                                    {"stability_on", stability::isOn()},
                                    {"blackbox_since", json::orNull(oldest)}}},
            {"crashes", crashes},
            {"excluded", excludedList},
            {"machine_checks", machineChecks(days)},
            {"tests", tests(crashes)}};
}

QJsonArray setExcluded(const QString &boot, bool excluded) {
    QJsonArray ids;
    for (const QJsonValue &v : config::get()["report_excluded"].toArray())
        if (v.toString() != boot) ids.append(v);
    if (excluded) ids.append(boot);
    config::update({{"report_excluded", ids}});
    return ids;
}

QJsonObject saveSymptoms(const QString &text) {
    config::update({{"report_symptoms", text.left(4000)}});
    const QJsonValue saved = config::get()["report_symptoms"];
    return {{"symptoms", saved.isString() ? saved : QJsonValue(QString())}};
}

} // namespace repairReport
