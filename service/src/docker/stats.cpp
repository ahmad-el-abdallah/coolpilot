#include "docker/stats.h"

#include "api.h"
#include "base/pyformat.h"
#include "base/timestamp.h"
#include "docker/answers.h"
#include "docker/containers.h"
#include "docker/engine.h"

#include <QJsonArray>
#include <QJsonObject>

namespace docker {

namespace {

using api::Done;
using engine::Response;

QJsonValue statsOf(const QJsonObject &s, const QString &id, const QString &name) {
    const QJsonObject cpu = obj(get(s, "cpu_stats", QJsonObject())), pre = obj(get(s, "precpu_stats", QJsonObject()));
    const double cpuDelta =
        obj(cpu["cpu_usage"])["total_usage"].toDouble() - obj(pre["cpu_usage"])["total_usage"].toDouble();
    const double systemDelta = cpu["system_cpu_usage"].toDouble() - pre["system_cpu_usage"].toDouble();
    double ncpu = cpu["online_cpus"].toDouble();
    if (ncpu == 0) ncpu = obj(cpu["cpu_usage"])["percpu_usage"].toArray().size();
    if (ncpu == 0) ncpu = 1;
    double cpuPercent = 0;
    if (systemDelta > 0 && cpuDelta > 0) cpuPercent = (cpuDelta / systemDelta) * ncpu * 100;

    const QJsonObject mem = obj(get(s, "memory_stats", QJsonObject())), memStats = obj(mem["stats"]);
    double cache = memStats["inactive_file"].toDouble();
    if (cache == 0) cache = memStats["cache"].toDouble();
    const double usage = qMax(mem["usage"].toDouble() - cache, 0.0), limit = mem["limit"].toDouble();
    const double memPercent = limit > 0 ? usage / limit * 100 : 0.0;

    double rx = 0, tx = 0;
    const QJsonObject nets = obj(s["networks"]);
    for (auto it = nets.begin(); it != nets.end(); ++it) {
        rx += it.value().toObject()["rx_bytes"].toDouble();
        tx += it.value().toObject()["tx_bytes"].toDouble();
    }
    double read = 0, write = 0;
    for (const QJsonValue &bv : obj(s["blkio_stats"])["io_service_bytes_recursive"].toArray()) {
        const QJsonObject b = bv.toObject();
        if (b["op"].toString() == QLatin1String("Read"))
            read += b["value"].toDouble();
        else if (b["op"].toString() == QLatin1String("Write"))
            write += b["value"].toDouble();
    }
    const double mb = 1024.0 * 1024.0;
    return QJsonObject{{"id", id},
                       {"name", name},
                       {"cpu_percent", py::round(cpuPercent, 1)},
                       {"memory_usage_mb", py::round(usage / mb, 1)},
                       {"memory_limit_mb", py::round(limit / mb, 1)},
                       {"memory_percent", py::round(memPercent, 1)},
                       {"network_rx_mb", py::round(rx / mb, 1)},
                       {"network_tx_mb", py::round(tx / mb, 1)},
                       {"block_read_mb", py::round(read / mb, 1)},
                       {"block_write_mb", py::round(write / mb, 1)},
                       {"pids", get(obj(s["pids_stats"]), "current", 0)},
                       {"timestamp", timestamp::now()}};
}

// One answer shared by whoever asks within two seconds, and one trip to the Engine at a time
struct StatsCache {
    double at = 0;
    QJsonArray data;
    bool busy = false;
    QList<Done> waiting;
};
StatsCache &statsCache() {
    static StatsCache c;
    return c;
}

void finishStats(const QJsonArray &rows, const QString &err) {
    StatsCache &c = statsCache();
    if (err.isEmpty()) {
        c.at = timestamp::now();
        c.data = rows;
    }
    c.busy = false;
    const QList<Done> waiting = c.waiting;
    c.waiting.clear();
    for (const Done &d : waiting) err.isEmpty() ? say(d, 200, rows) : fail(d, err);
}

} // namespace

void containerStats(const Done &done) {
    StatsCache &c = statsCache();
    if (c.busy) {
        c.waiting.append(done);
        return;
    }
    if (timestamp::now() - c.at < 2.0) return say(done, 200, c.data);
    c.busy = true;
    c.waiting.append(done);
    inspectAll(false, [](QList<QJsonObject> running, QString err) {
        if (!err.isEmpty()) return finishStats({}, QStringLiteral("Failed to get stats: ") + err);
        std::vector<std::pair<QString, engine::Query>> gets;
        for (const QJsonObject &a : running)
            gets.push_back({QStringLiteral("/containers/%1/stats").arg(a["Id"].toString()),
                            {{QStringLiteral("stream"), QStringLiteral("False")}}});
        engine::all(gets, [running](std::vector<Response> answers) {
            QJsonArray rows;
            for (size_t i = 0; i < answers.size(); ++i) // a container whose numbers can't be had is left out
                if (answers[i].ok() && answers[i].json().isObject())
                    rows.append(statsOf(answers[i].json().toObject(), shortId(running[i]), containerName(running[i])));
            finishStats(rows, QString());
        });
    });
}

} // namespace docker
