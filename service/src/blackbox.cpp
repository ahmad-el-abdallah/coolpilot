#include "blackbox.h"

#include "config.h"
#include "crashdiag.h"
#include "hardware.h"
#include "pyformat.h"
#include "session.h"
#include "sqlite.h"
#include "sysfs.h"
#include "tuning.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QObject>
#include <QSet>
#include <QTimer>
#include <cmath>
#include <memory>

namespace blackbox {

namespace {

constexpr double GPU_EVERY = 30.0;
constexpr int SAMPLE_DAYS = 3;
constexpr int MINUTE_DAYS = 365;
constexpr int CRASH_WINDOW = 120;  // seconds of readings kept per crash

// The order is the order of the columns in `samples`. Whole numbers are stored as integers, the rest as REAL or TEXT, as Python did.
const QStringList COLS{"ts", "boot", "cpu_temp", "cpu_mhz", "cpu_usage", "load1", "gpu_temp", "gpu_w", "gpu_state",
                       "ssd_temp", "ram_temp", "fan1", "fan2", "bat_w", "bat_v", "bat_pct", "ac", "profile", "stability"};
const QStringList WHOLE{"cpu_mhz", "fan1", "fan2", "bat_pct", "ac", "stability"};

const QString SCHEMA = QStringLiteral(
    "CREATE TABLE IF NOT EXISTS samples (ts, boot, cpu_temp, cpu_mhz, cpu_usage, load1, gpu_temp, gpu_w, gpu_state, ssd_temp, ram_temp, fan1, fan2, "
    "bat_w, bat_v, bat_pct, ac, profile, stability);\n"
    "CREATE INDEX IF NOT EXISTS samples_ts ON samples(ts);\n"
    "CREATE INDEX IF NOT EXISTS samples_boot ON samples(boot, ts);\n"
    "CREATE TABLE IF NOT EXISTS minutes (\n"
    "  ts INTEGER, boot TEXT, n INTEGER, cpu_temp REAL, cpu_temp_max REAL, gpu_temp REAL, gpu_temp_max REAL,\n"
    "  cpu_usage REAL, bat_w REAL, fan REAL, ac INTEGER, stability INTEGER, profile TEXT,\n"
    "  PRIMARY KEY (ts, boot));\n"
    "CREATE TABLE IF NOT EXISTS crashes (boot TEXT PRIMARY KEY, start REAL, end REAL, samples TEXT);\n"
    "CREATE TABLE IF NOT EXISTS shutdowns (boot TEXT PRIMARY KEY, ts REAL);\n");

QString g_dir = QStringLiteral("/var/lib/coolpilot");
double g_interval = 2;
std::unique_ptr<sqlite::Database> g_db;
QString g_error;
QJsonObject g_last;
QTimer *g_timer = nullptr;

double now() { return static_cast<double>(QDateTime::currentMSecsSinceEpoch()) / 1000.0; }

QString dbPath() { return g_dir + QStringLiteral("/blackbox.db"); }

QString bootId() { return sysfs::read(QStringLiteral("proc/sys/kernel/random/boot_id")).value_or(QStringLiteral("unknown")).remove(QLatin1Char('-')); }

bool recording() {
    const QJsonValue v = config::get()[QStringLiteral("blackbox")];
    return !(v.isBool() && !v.toBool());
}

// The history, opened the first time it is needed (throws sqlite::Error)
sqlite::Database &db() {
    if (!g_db) {
        QDir().mkpath(g_dir);
        auto d = std::make_unique<sqlite::Database>(dbPath());
        d->exec(QStringLiteral("PRAGMA journal_mode=WAL"));
        d->exec(QStringLiteral("PRAGMA synchronous=FULL"));  // each reading is on disk before the next one
        d->script(SCHEMA);
        g_db = std::move(d);
    }
    return *g_db;
}

QJsonValue number(const std::optional<double> &v) { return v ? QJsonValue(*v) : QJsonValue(QJsonValue::Null); }

class Sampler {
public:
    QJsonObject sample() {
        const double t = now();
        std::optional<QString> cpu;
        for (const char *driver : {"k10temp", "zenpower", "coretemp"}) {
            cpu = sysfs::findHwmon(QString::fromLatin1(driver));
            if (cpu) break;
        }
        const auto nvme = sysfs::findHwmon(QStringLiteral("nvme"));
        const auto asus = sysfs::findHwmon(QStringLiteral("asus"));
        std::optional<double> ram;
        for (const QString &d : sysfs::findAllHwmon(QStringLiteral("spd5118"))) {
            const auto v = sensors::readMilli(d + QStringLiteral("/temp1_input"));
            if (v && (!ram || *v > *ram)) ram = v;
        }
        const QString bat = sysfs::battery().value_or(QStringLiteral("sys/class/power_supply/none"));
        const auto [volt, power] = sensors::batteryVoltPower(bat);
        const auto [gpuTemp, gpuWatts, gpuState] = gpuReading(t);
        const QStringList load = sysfs::read(QStringLiteral("proc/loadavg")).value_or(QStringLiteral("0")).split(QLatin1Char(' '), Qt::SkipEmptyParts);
        const auto fan = [&](int n) -> QJsonValue {
            const auto v = asus ? sysfs::readInt(*asus + QStringLiteral("/fan%1_input").arg(n)) : std::nullopt;
            return v ? QJsonValue(static_cast<double>(*v)) : QJsonValue(QJsonValue::Null);
        };
        const auto capacity = sysfs::readInt(bat + QStringLiteral("/capacity"));
        const auto profile = sysfs::read(QStringLiteral("sys/firmware/acpi/platform_profile"));
        return {
            {"ts", t}, {"boot", bootId()},
            {"cpu_temp", cpu ? number(sensors::readMilli(*cpu + QStringLiteral("/temp1_input"))) : QJsonValue(QJsonValue::Null)},
            {"cpu_mhz", sensors::cpuMhz()["avg"]},
            {"cpu_usage", number(usage())},
            {"load1", load.isEmpty() ? 0.0 : load.first().toDouble()},
            {"gpu_temp", gpuTemp}, {"gpu_w", gpuWatts}, {"gpu_state", gpuState},
            {"ssd_temp", nvme ? number(sensors::readMilli(*nvme + QStringLiteral("/temp1_input"))) : QJsonValue(QJsonValue::Null)},
            {"ram_temp", number(ram)},
            {"fan1", fan(1)}, {"fan2", fan(2)},
            {"bat_w", power && *power ? QJsonValue(std::round(static_cast<double>(*power) / 1e6 * 100) / 100) : QJsonValue(QJsonValue::Null)},
            {"bat_v", volt && *volt ? QJsonValue(std::round(static_cast<double>(*volt) / 1e6 * 1000) / 1000) : QJsonValue(QJsonValue::Null)},
            {"bat_pct", capacity ? QJsonValue(static_cast<double>(*capacity)) : QJsonValue(QJsonValue::Null)},
            {"ac", sysfs::onAc() ? 1 : 0},
            {"profile", profile ? QJsonValue(*profile) : QJsonValue(QJsonValue::Null)},
            {"stability", stability::isOn() ? 1 : 0},
        };
    }

private:
    struct Stat { qint64 idle = 0, total = 0; };
    std::optional<Stat> m_prev;
    double m_gpuAt = 0;
    QJsonValue m_gpuTemp, m_gpuWatts;

    std::optional<double> usage() {
        const auto text = sysfs::read(QStringLiteral("proc/stat"));
        if (!text || text->isEmpty()) return std::nullopt;
        const QStringList parts = text->split(QLatin1Char('\n')).first().split(QLatin1Char(' '), Qt::SkipEmptyParts);
        Stat cur;
        for (int i = 1; i < parts.size(); ++i) cur.total += parts[i].toLongLong();
        if (parts.size() > 5) cur.idle = parts[4].toLongLong() + parts[5].toLongLong();
        const auto prev = m_prev;
        m_prev = cur;
        if (!prev || cur.total == prev->total) return std::nullopt;
        return py::round(100.0 * (1.0 - static_cast<double>(cur.idle - prev->idle) / static_cast<double>(cur.total - prev->total)), 1);
    }

    // (temperature, watts, state). nvidia-smi only every GPU_EVERY seconds, and never while the card sleeps: asking wakes it up.
    std::tuple<QJsonValue, QJsonValue, QJsonValue> gpuReading(double t) {
        const auto state = gpu::powerState();
        const QJsonValue stateValue = state ? QJsonValue(*state) : QJsonValue(QJsonValue::Null);
        if (!state || *state == QLatin1String("suspended")) return {QJsonValue(QJsonValue::Null), QJsonValue(QJsonValue::Null), stateValue};
        if (t - m_gpuAt >= GPU_EVERY) {
            const QJsonObject snap = gpu::snapshot();
            m_gpuTemp = snap["temp"].isUndefined() ? QJsonValue(QJsonValue::Null) : snap["temp"];
            m_gpuWatts = snap["watts"].isUndefined() ? QJsonValue(QJsonValue::Null) : snap["watts"];
            m_gpuAt = t;
        }
        return {m_gpuTemp.isUndefined() ? QJsonValue(QJsonValue::Null) : m_gpuTemp, m_gpuWatts.isUndefined() ? QJsonValue(QJsonValue::Null) : m_gpuWatts, stateValue};
    }
};

QVariant cell(const QString &col, const QJsonValue &v) {
    if (v.isNull() || v.isUndefined()) return {};
    if (v.isString()) return v.toString();
    if (WHOLE.contains(col)) return static_cast<qlonglong>(std::llround(v.toDouble()));
    return v.toDouble();
}

void record(const QJsonObject &s) {
    QVariantList args;
    for (const QString &c : COLS) args << cell(c, s[c]);
    db().exec(QStringLiteral("INSERT INTO samples (%1) VALUES (%2)").arg(COLS.join(QStringLiteral(", ")), QStringList(COLS.size(), QStringLiteral("?")).join(QStringLiteral(", "))), args);
}

// Aggregate the finished minutes into `minutes` (safe to repeat)
void rollup() {
    const double until = std::floor(now() / 60) * 60;
    const QVariant last = db().scalar(QStringLiteral("SELECT MAX(ts) FROM minutes"));
    const double since = last.isValid() ? last.toDouble() + 60 : 0;
    db().exec(QStringLiteral(
                  "INSERT OR REPLACE INTO minutes (ts, boot, n, cpu_temp, cpu_temp_max, gpu_temp, gpu_temp_max, cpu_usage, bat_w, fan, ac, stability, profile) "
                  "SELECT CAST(ts / 60 AS INTEGER) * 60 AS m, boot, COUNT(*), AVG(cpu_temp), MAX(cpu_temp), AVG(gpu_temp), MAX(gpu_temp), AVG(cpu_usage), AVG(bat_w), "
                  "AVG((COALESCE(fan1, 0) + COALESCE(fan2, 0)) / 2.0), MAX(ac), MAX(stability), MAX(profile) "
                  "FROM samples WHERE ts >= ? AND ts < ? GROUP BY m, boot"),
              {since, until});
}

void prune() {
    const double t = now();
    db().exec(QStringLiteral("DELETE FROM samples WHERE ts < ?"), {t - SAMPLE_DAYS * 86400.0});
    db().exec(QStringLiteral("DELETE FROM minutes WHERE ts < ?"), {t - MINUTE_DAYS * 86400.0});
}

// Keep the last CRASH_WINDOW seconds of every session that ended in a crash
void captureCrashes() {
    QSet<QString> known;
    for (const QJsonObject &r : db().rows(QStringLiteral("SELECT boot FROM crashes"))) known.insert(r["boot"].toString());
    for (const QJsonValue &v : crashdiag::crashHistory(60)) {
        const QJsonObject b = v.toObject();
        const QString boot = b["boot_id"].toString();
        if (b["ending"].toString() != QLatin1String("crash") || known.contains(boot)) continue;
        const QList<QJsonObject> rows = db().rows(
            QStringLiteral("SELECT * FROM samples WHERE boot = ? AND ts >= (SELECT MAX(ts) FROM samples WHERE boot = ?) - ? ORDER BY ts"), {boot, boot, CRASH_WINDOW});
        QJsonArray samples;
        for (const QJsonObject &r : rows) samples.append(r);
        db().exec(QStringLiteral("INSERT OR REPLACE INTO crashes (boot, start, end, samples) VALUES (?, ?, ?, ?)"),
                  {boot, b["start"].toDouble(), b["end"].toDouble(), rows.isEmpty() ? QVariant() : QVariant(QString::fromUtf8(QJsonDocument(samples).toJson(QJsonDocument::Compact)))});
    }
}

struct Loop : QObject {
    Sampler sampler;
    double lastMinute = now(), lastPrune = now(), lastCrashCheck = now();

    void tick() {
        const bool recordIt = recording();
        if (!recordIt && !alerts::state()[QStringLiteral("enabled")].toBool()) return;
        try {
            const QJsonObject s = sampler.sample();
            alerts::watchReading(s);  // alerts work even with the recorder switched off
            const double t = now();
            if (!recordIt) {
                lastMinute = t;
                return;
            }
            record(s);
            g_last = s;
            g_error.clear();
            if (std::floor(t / 60) != std::floor(lastMinute / 60)) {
                rollup();
                lastMinute = t;
            }
            if (t - lastCrashCheck > 600) {
                captureCrashes();
                lastCrashCheck = t;
            }
            if (t - lastPrune > 3600) {
                prune();
                lastPrune = t;
            }
        } catch (const sqlite::Error &e) {
            g_error = e.message;
        }
    }
};

}  // namespace

void configure(const QString &dataDir, double intervalSeconds) {
    g_dir = dataDir;
    g_interval = intervalSeconds;
}

void markCleanShutdown() {
    try {
        db().exec(QStringLiteral("INSERT OR REPLACE INTO shutdowns (boot, ts) VALUES (?, ?)"), {bootId(), now()});
    } catch (const sqlite::Error &) {
    }
}

void start() {
    if (g_timer) return;
    try {
        db().exec(QStringLiteral("DELETE FROM shutdowns WHERE boot = ?"), {bootId()});  // running again in a session that was marked as stopped
        rollup();  // the previous session's last minutes, incl. a crash
        captureCrashes();
        const QJsonArray crashes = crashEvents(5);
        if (!crashes.isEmpty()) alerts::crashHappened(crashes.first().toObject());
    } catch (const sqlite::Error &e) {
        g_error = e.message;
        return;
    }
    auto *loop = new Loop;
    g_timer = new QTimer(loop);
    g_timer->setInterval(std::max(1, static_cast<int>(std::lround(g_interval * 1000))));
    QObject::connect(g_timer, &QTimer::timeout, loop, [loop] { loop->tick(); });
    g_timer->start();
}

QJsonObject lastSample() { return g_last; }

QJsonObject status() {
    qint64 size = 0;
    for (const QString &p : {dbPath(), dbPath() + QStringLiteral("-wal")}) size += QFileInfo(p).exists() ? QFileInfo(p).size() : 0;
    QJsonObject out{{"enabled", recording()}, {"interval", g_interval}, {"running", g_timer != nullptr}, {"error", g_error.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(g_error)},
                    {"db_bytes", static_cast<double>(size)}, {"last", g_last.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(g_last)},
                    {"oldest", QJsonValue::Null}, {"samples", 0}, {"crashes_kept", 0}};
    if (QFileInfo::exists(dbPath())) {
        try {
            const QVariant oldest = db().scalar(QStringLiteral("SELECT MIN(ts) FROM minutes"));
            out["oldest"] = oldest.isValid() ? QJsonValue(oldest.toDouble()) : QJsonValue(QJsonValue::Null);
            out["samples"] = db().scalar(QStringLiteral("SELECT COUNT(*) FROM samples")).toLongLong();
            out["crashes_kept"] = db().scalar(QStringLiteral("SELECT COUNT(*) FROM crashes WHERE samples IS NOT NULL")).toLongLong();
        } catch (const sqlite::Error &) {
        }
    }
    return out;
}


// Boot list built from the black box's own data, for a system with no journald: a boot with no clean-shutdown marker, that isn't the one
// running, ended in a freeze, reset or power loss.
QJsonArray bootsFromSamples(int limit) {
    if (!QFileInfo::exists(dbPath())) return {};
    const QString current = bootId();
    struct Span { double start = 0, last = 0; };
    QHash<QString, Span> boots;
    QSet<QString> clean;
    try {
        rollup();  // catch up the current boot's last finished minute
        for (const QJsonObject &r : db().rows(QStringLiteral("SELECT boot, MIN(ts) AS start, MAX(ts) AS last FROM minutes GROUP BY boot ORDER BY start DESC LIMIT ?"), {limit}))
            boots[r["boot"].toString()] = {r["start"].toDouble(), r["last"].toDouble()};
        if (!boots.contains(current)) {
            // too new for a rolled-up minute yet: the raw samples
            const auto r = db().rows(QStringLiteral("SELECT MIN(ts) AS start, MAX(ts) AS last FROM samples WHERE boot = ?"), {current});
            if (!r.isEmpty() && !r.first()["start"].isNull()) boots[current] = {r.first()["start"].toDouble(), r.first()["last"].toDouble()};
        }
        for (const QJsonObject &r : db().rows(QStringLiteral("SELECT boot FROM shutdowns"))) clean.insert(r["boot"].toString());
    } catch (const sqlite::Error &) {
        return {};
    }
    QList<QPair<QString, Span>> ordered;
    for (auto it = boots.begin(); it != boots.end(); ++it) ordered.append({it.key(), it.value()});
    std::sort(ordered.begin(), ordered.end(), [](const auto &a, const auto &b) { return a.second.start > b.second.start; });
    QJsonArray out;
    int rank = 0;
    for (int i = 0; i < ordered.size() && i < limit; ++i) {
        const auto &[boot, span] = ordered[i];
        const bool running = boot == current;
        const int index = running ? 0 : -(++rank);
        const double end = running ? now() : span.last + 60;
        out.append(QJsonObject{{"index", index}, {"boot_id", boot}, {"start", span.start}, {"end", end},
                               {"ending", running ? QStringLiteral("running") : clean.contains(boot) ? QStringLiteral("clean") : QStringLiteral("crash")},
                               {"minutes", py::round((end - span.start) / 60, 1)}});
    }
    return out;
}

namespace {

// What the laptop was doing in the recorded window before a crash
QJsonObject summary(const QJsonArray &samples, double end) {
    if (samples.isEmpty()) return {};
    const auto peak = [&](const char *k) -> QJsonValue {
        bool any = false;
        double best = 0;
        for (const QJsonValue &v : samples) {
            const QJsonValue x = v.toObject()[QLatin1String(k)];
            if (x.isNull() || x.isUndefined()) continue;
            best = any ? std::max(best, x.toDouble()) : x.toDouble();
            any = true;
        }
        return any ? QJsonValue(best) : QJsonValue(QJsonValue::Null);
    };
    const auto mean = [&](const char *k) -> QJsonValue {
        double sum = 0;
        int n = 0;
        for (const QJsonValue &v : samples) {
            const QJsonValue x = v.toObject()[QLatin1String(k)];
            if (x.isNull() || x.isUndefined()) continue;
            sum += x.toDouble();
            ++n;
        }
        return n ? QJsonValue(py::round(sum / n, 1)) : QJsonValue(QJsonValue::Null);
    };
    const QJsonObject first = samples.first().toObject(), last = samples.last().toObject();
    const auto orNull = [&](const QJsonObject &o, const char *k) { const QJsonValue v = o[QLatin1String(k)]; return v.isUndefined() ? QJsonValue(QJsonValue::Null) : v; };
    const double lastTs = last["ts"].toDouble();
    return {{"seconds", std::nearbyint(lastTs - first["ts"].toDouble())}, {"last_ts", lastTs},
            {"gap_to_end", end != 0 ? QJsonValue(py::round(end - lastTs, 1)) : QJsonValue(QJsonValue::Null)},
            {"cpu_temp_last", orNull(last, "cpu_temp")}, {"cpu_temp_max", peak("cpu_temp")},
            {"cpu_usage_avg", mean("cpu_usage")}, {"cpu_mhz_last", orNull(last, "cpu_mhz")},
            {"gpu_temp_max", peak("gpu_temp")}, {"gpu_state", orNull(last, "gpu_state")},
            {"ssd_temp_max", peak("ssd_temp")}, {"ram_temp_max", peak("ram_temp")},
            {"bat_w_last", orNull(last, "bat_w")}, {"ac", py::truthy(last["ac"])},
            {"profile", orNull(last, "profile")}, {"stability", py::truthy(last["stability"])}};
}

QJsonArray parseSamples(const QJsonValue &text) {
    if (!text.isString()) return {};
    return QJsonDocument::fromJson(text.toString().toUtf8()).array();
}

}  // namespace

QJsonArray crashEvents(int limit) {
    QHash<QString, QJsonArray> kept;
    if (QFileInfo::exists(dbPath())) {
        try {
            for (const QJsonObject &r : db().rows(QStringLiteral("SELECT boot, samples FROM crashes"))) kept[r["boot"].toString()] = parseSamples(r["samples"]);
        } catch (const sqlite::Error &) {
        }
    }
    QJsonArray out;
    for (const QJsonValue &v : crashdiag::crashHistory(limit)) {
        const QJsonObject b = v.toObject();
        if (b["ending"].toString() != QLatin1String("crash")) continue;
        const QJsonArray samples = kept.value(b["boot_id"].toString());
        out.append(QJsonObject{{"boot", b["boot_id"]}, {"start", b["start"]}, {"end", b["end"]}, {"minutes", b["minutes"]},
                               {"recorded", !samples.isEmpty()}, {"summary", summary(samples, b["end"].toDouble())}});
    }
    return out;
}

std::optional<QJsonObject> crashDetail(const QString &boot) {
    if (!QFileInfo::exists(dbPath())) return std::nullopt;
    QList<QJsonObject> rows;
    try {
        rows = db().rows(QStringLiteral("SELECT * FROM crashes WHERE boot = ?"), {boot});
    } catch (const sqlite::Error &) {
        return std::nullopt;
    }
    if (rows.isEmpty()) return std::nullopt;
    const QJsonObject r = rows.first();
    const QJsonArray samples = parseSamples(r["samples"]);
    return QJsonObject{{"boot", boot}, {"start", r["start"]}, {"end", r["end"]}, {"samples", samples}, {"summary", summary(samples, r["end"].toDouble())}};
}

QJsonObject history(const QString &range) {
    static const QList<std::tuple<QString, double, int>> RANGES{{"6h", 6 * 3600.0, 60}, {"24h", 86400.0, 240}, {"7d", 7 * 86400.0, 1800},
                                                                  {"30d", 30 * 86400.0, 7200}, {"90d", 90 * 86400.0, 21600}};
    double span = 0;
    int bucket = 0;
    for (const auto &[name, s, b] : RANGES)
        if (name == range) { span = s; bucket = b; }
    if (bucket == 0) {
        QStringList names;
        for (const auto &r : RANGES) names << std::get<0>(r);
        throw Failure{QStringLiteral("range must be one of %1").arg(py::repr(names))};
    }
    const double t = now();
    QJsonArray points;
    QJsonValue oldest = QJsonValue::Null;
    if (QFileInfo::exists(dbPath())) {
        try {
            rollup();  // include the minutes finished since the recorder last rolled up
            const QVariant o = db().scalar(QStringLiteral("SELECT MIN(ts) FROM minutes"));
            if (o.isValid()) oldest = o.toDouble();
            const auto rows = db().rows(QStringLiteral(
                                            "SELECT CAST(ts / ? AS INTEGER) * ? AS t, AVG(cpu_temp) AS cpu, MAX(cpu_temp_max) AS cpu_max, AVG(gpu_temp) AS gpu, MAX(gpu_temp_max) AS gpu_max, "
                                            "AVG(cpu_usage) AS usage, AVG(bat_w) AS bat_w, AVG(fan) AS fan, AVG(ac) AS ac, AVG(stability) AS stab, SUM(n) AS n "
                                            "FROM minutes WHERE ts >= ? GROUP BY t ORDER BY t"),
                                        {bucket, bucket, t - span});
            for (QJsonObject r : rows) {
                for (auto it = r.begin(); it != r.end(); ++it)
                    if (it.value().isDouble()) it.value() = py::round(it.value().toDouble(), 1);
                points.append(r);
            }
        } catch (const sqlite::Error &) {
        }
    }
    QJsonArray crashes;
    for (const QJsonValue &v : crashdiag::crashHistory(200)) {
        const QJsonObject b = v.toObject();
        if (b["ending"].toString() == QLatin1String("crash") && b["end"].toDouble() >= t - span)
            crashes.append(QJsonObject{{"t", b["end"]}, {"boot", b["boot_id"]}, {"minutes", b["minutes"]}});
    }
    return {{"range", range}, {"bucket", bucket}, {"from", t - span}, {"to", t}, {"oldest", oldest}, {"points", points}, {"crashes", crashes}};
}

}  // namespace blackbox
