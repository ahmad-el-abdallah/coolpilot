#include "docker/containers.h"

#include "api.h"
#include "base/jsonutil.h"
#include "base/pyformat.h"
#include "docker/answers.h"
#include "docker/engine.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>

#include <cmath>

namespace docker {

namespace {

using api::Done;
using engine::Response;

QJsonArray parsePorts(const QJsonValue &portsValue) {
    QJsonArray out;
    const QJsonObject ports = portsValue.toObject();
    for (auto it = ports.begin(); it != ports.end(); ++it) {
        const QJsonValue bindings = it.value();
        if (py::truthy(bindings)) {
            for (const QJsonValue &bv : bindings.toArray()) {
                const QJsonObject b = bv.toObject();
                const QString ip = get(b, "HostIp", QString()).toString(),
                              port = get(b, "HostPort", QString()).toString();
                if (!ip.isEmpty() && ip != QLatin1String("0.0.0.0"))
                    out.append(QStringLiteral("%1:%2->%3").arg(ip, port, it.key()));
                else
                    out.append(QStringLiteral("%1->%2").arg(port, it.key()));
            }
        } else {
            out.append(QStringLiteral("%1 (not published)").arg(it.key()));
        }
    }
    return out;
}

QJsonObject composeMeta(const QJsonValue &labelsValue) {
    const QJsonObject labels = labelsValue.toObject();
    return {
        {"project", get(labels, "com.docker.compose.project", QString())},
        {"service", get(labels, "com.docker.compose.service", QString())},
        {"working_dir", get(labels, "com.docker.compose.project.working_dir", QString())},
        {"oneoff", py::str(get(labels, "com.docker.compose.oneoff", QString())).toLower() == QLatin1String("true")}};
}
QString containerStatus(const QJsonObject &attrs) { return obj(attrs["State"])["Status"].toString(); }

// Look the container up, then ask the Engine to do `method path` on its full id (what the SDK does); `after(response)`
// gets the answer
void onContainer(const QString &ref, const QString &method, const QString &verb, const engine::Query &query,
                 const QByteArray &payload, int idleMs, const Done &done,
                 std::function<void(const QJsonObject &c)> success) {
    oneContainer(ref, [=](QJsonObject c, QString err) {
        if (!err.isEmpty()) return fail(done, err);
        const QString id = c["Id"].toString();
        const QString path = QStringLiteral("/containers/%1").arg(engine::quote(id)) +
                             (verb.isEmpty() ? QString() : QStringLiteral("/") + verb);
        engine::request(method, path, query, payload, idleMs, [=](const Response &r) {
            if (!r.ok()) return fail(done, apiError(r, QStringLiteral("Container %1").arg(ref)));
            success(c);
        });
    });
}

// docker.utils.parse_bytes: "512m", "1g", "100", "64mb", 2048; the words of its errors are the SDK's
bool parseBytes(const QJsonValue &v, QJsonValue *out, QString *error) {
    if (v.isDouble() || v.isBool()) {
        *out = v;
        return true;
    }
    if (!v.isString()) {
        *error = QStringLiteral("unsupported value for memory");
        return false;
    }
    QString s = v.toString();
    if (s.isEmpty()) {
        *out = 0;
        return true;
    }
    if (s.size() >= 2 && s[s.size() - 2].isLetter() && s[s.size() - 1].isLetter() &&
        (s.endsWith(QLatin1Char('b')) || s.endsWith(QLatin1Char('B'))))
        s.chop(1);
    QString suffix = s.right(1).toLower();
    QString digits;
    if (suffix.at(0).isDigit()) {
        digits = s;
        suffix = QStringLiteral("b");
    } else {
        digits = s.left(s.size() - 1);
    }
    static const QHash<QString, double> units{
        {"b", 1.0}, {"k", 1024.0}, {"m", 1024.0 * 1024}, {"g", 1024.0 * 1024 * 1024}};
    if (!units.contains(suffix)) {
        *error = QStringLiteral("The specified value for memory (%1) should specify the units. The postfix should be "
                                "one of the `b` `k` `m` `g` characters")
                     .arg(v.toString());
        return false;
    }
    double d = 0;
    QString why;
    if (!py::floatFromValue(QJsonValue(digits), &d, &why)) {
        *error = QStringLiteral("Failed converting the string value for memory (%1) to an integer.").arg(digits);
        return false;
    }
    d *= units[suffix];
    if (std::isinf(d)) {
        *error = QStringLiteral("cannot convert float infinity to integer");
        return false;
    }
    if (std::isnan(d)) {
        *error = QStringLiteral("cannot convert float NaN to integer");
        return false;
    }
    *out = static_cast<qint64>(d); // int(), which cuts toward zero
    return true;
}

} // namespace

QString shortId(const QJsonObject &attrs) { return attrs["Id"].toString().left(12); }
QString containerName(const QJsonObject &attrs) {
    QString n = attrs["Name"].toString();
    while (n.startsWith(QLatin1Char('/'))) n.remove(0, 1);
    return n;
}

void inspectAll(bool all, std::function<void(QList<QJsonObject>, QString)> done) {
    engine::get(
        QStringLiteral("/containers/json"),
        [done](const Response &list) {
            if (!list.ok()) return done({}, list.failure());
            std::vector<std::pair<QString, engine::Query>> gets;
            for (const QJsonValue &c : list.json().toArray())
                gets.push_back(
                    {QStringLiteral("/containers/%1/json").arg(engine::quote(c.toObject()["Id"].toString())), {}});
            engine::all(gets, [done](std::vector<Response> answers) {
                QList<QJsonObject> out;
                for (const Response &r : answers) {
                    if (!r.ok()) return done({}, r.failure());
                    out.append(r.json().toObject());
                }
                done(out, QString());
            });
        },
        {{QStringLiteral("all"), all ? QStringLiteral("1") : QStringLiteral("0")}});
}

void listContainers(bool all, const Done &done) {
    inspectAll(all, [done](QList<QJsonObject> found, QString err) {
        if (!err.isEmpty()) return fail(done, QStringLiteral("Failed to list containers: ") + err);
        QJsonArray rows;
        for (const QJsonObject &a : found) {
            const QJsonObject config = obj(a["Config"]), host = obj(a["HostConfig"]), state = obj(a["State"]);
            QJsonObject row{{"id", shortId(a)},
                            {"name", containerName(a)},
                            {"image", get(config, "Image", QString())},
                            {"status", containerStatus(a)},
                            {"state", get(state, "Status", QString())},
                            {"ports", parsePorts(get(obj(a["NetworkSettings"]), "Ports", QJsonObject()))},
                            {"created", shortTime(get(a, "Created", QString()))},
                            {"restart_policy", get(obj(host["RestartPolicy"]), "Name", QStringLiteral("no"))},
                            {"labels", orElse(get(config, "Labels", QJsonObject()), QJsonObject())}};
            json::merge(row, composeMeta(config["Labels"]));
            rows.append(row);
        }
        say(done, 200, rows);
    });
}

void oneContainer(const QString &ref, std::function<void(QJsonObject, QString)> done) {
    engine::get(QStringLiteral("/containers/%1/json").arg(engine::quote(ref)), [done, ref](const Response &r) {
        if (!r.ok()) return done({}, apiError(r, QStringLiteral("Container %1").arg(ref)));
        done(r.json().toObject(), QString());
    });
}

void inspectContainer(const QString &ref, const Done &done) {
    oneContainer(ref, [done](QJsonObject a, QString err) { err.isEmpty() ? say(done, 200, a) : fail(done, err); });
}

void containerDetails(const QString &ref, const Done &done) {
    oneContainer(ref, [done](QJsonObject a, QString err) {
        if (!err.isEmpty()) return fail(done, err);
        const QJsonObject state = obj(a["State"]), config = obj(a["Config"]), host = obj(a["HostConfig"]),
                          net = obj(a["NetworkSettings"]);
        const QJsonObject health = obj(get(state, "Health", QJsonObject()));
        QJsonObject networks;
        const QJsonObject nets = obj(get(net, "Networks", QJsonObject()));
        for (auto it = nets.begin(); it != nets.end(); ++it) {
            const QJsonObject n = it.value().toObject();
            networks[it.key()] = QJsonObject{{"ip", get(n, "IPAddress", QString())},
                                             {"gateway", get(n, "Gateway", QString())},
                                             {"mac", get(n, "MacAddress", QString())}};
        }
        QJsonArray mounts;
        for (const QJsonValue &mv : a["Mounts"].toArray()) {
            const QJsonObject m = mv.toObject();
            mounts.append(QJsonObject{{"type", get(m, "Type", QString())},
                                      {"source", get(m, "Source", QString())},
                                      {"destination", get(m, "Destination", QString())},
                                      {"mode", get(m, "Mode", QString())},
                                      {"rw", get(m, "RW", false)},
                                      {"propagation", get(m, "Propagation", QString())}});
        }
        QJsonArray log;
        const QJsonArray hl = health["Log"].toArray();
        if (py::truthy(health["Log"]))
            for (int i = qMax(0, hl.size() - 5); i < hl.size(); ++i) log.append(hl[i]);
        const double nano = host["NanoCpus"].toDouble();
        const QJsonObject retry = obj(get(host, "RestartPolicy", QJsonObject()));
        say(done, 200,
            QJsonObject{
                {"id", shortId(a)},
                {"name", containerName(a)},
                {"status", containerStatus(a)},
                {"image", get(config, "Image", QString())},
                {"state", get(state, "Status", QString())},
                {"created", shortTime(get(a, "Created", QString()))},
                {"started_at", shortTime(get(state, "StartedAt", QString()))},
                {"finished_at", shortTime(get(state, "FinishedAt", QString()))},
                {"exit_code", get(state, "ExitCode", 0)},
                {"restart_policy", get(retry, "Name", QStringLiteral("no"))},
                {"restart_count", get(retry, "MaximumRetryCount", 0)},
                {"ports", parsePorts(get(net, "Ports", QJsonObject()))},
                {"labels", orElse(get(config, "Labels", QJsonObject()), QJsonObject())},
                {"env", get(config, "Env", QJsonArray())},
                {"cmd", get(config, "Cmd", QJsonArray())},
                {"entrypoint", get(config, "Entrypoint", QJsonArray())},
                {"working_dir", get(config, "WorkingDir", QString())},
                {"user", get(config, "User", QString())},
                {"networks", networks},
                {"mounts", mounts},
                {"health", QJsonObject{{"status", get(health, "Status", QStringLiteral("none"))}, {"log", log}}},
                {"resources", QJsonObject{{"cpus", py::truthy(host["NanoCpus"]) ? QJsonValue(nano / 1e9)
                                                                                : QJsonValue(QJsonValue::Null)},
                                          {"memory_limit", get(host, "Memory", 0)},
                                          {"memory_swap_limit", get(host, "MemorySwap", 0)},
                                          {"cpuset_cpus", get(host, "CpusetCpus", QString())},
                                          {"cpu_shares", get(host, "CpuShares", 0)},
                                          {"blkio_weight", get(host, "BlkioWeight", 0)},
                                          {"oom_score_adj", get(host, "OomScoreAdj", 0)},
                                          {"oom_kill_disable", get(host, "OomKillDisable", false)}}},
                {"hostname", get(config, "Hostname", QString())},
                {"domainname", get(config, "Domainname", QString())}});
    });
}

void simpleAction(const QString &ref, const QString &action, const engine::Query &query, int idleMs, const Done &done) {
    const QString verb = action == QLatin1String("remove") ? QString() : action;
    onContainer(ref, action == QLatin1String("remove") ? QStringLiteral("DELETE") : QStringLiteral("POST"), verb, query,
                {}, idleMs, done, [=](const QJsonObject &c) {
                    say(done, 200, QJsonObject{{"ok", true}, {"action", action}, {"container", shortId(c)}});
                });
}

void setRestartPolicy(const QString &ref, const QString &policy, const Done &done) {
    static const QStringList valid{QStringLiteral("no"), QStringLiteral("always"), QStringLiteral("unless-stopped"),
                                   QStringLiteral("on-failure")};
    if (!valid.contains(policy))
        return fail(done,
                    QStringLiteral(
                        "Invalid restart policy: %1. Must be one of {'always', 'no', 'on-failure', 'unless-stopped'}")
                        .arg(policy));
    const QByteArray payload = compact(QJsonObject{{"RestartPolicy", QJsonObject{{"Name", policy}}}});
    onContainer(ref, QStringLiteral("POST"), QStringLiteral("update"), {}, payload, 15000, done,
                [=](const QJsonObject &c) {
                    say(done, 200, QJsonObject{{"ok", true}, {"container", shortId(c)}, {"restart_policy", policy}});
                });
}

void updateContainer(const QString &ref, const QJsonObject &changes, const Done &done) {
    for (const char *key : {"oom_score_adj", "oom_kill_disable"})
        if (changes.contains(QLatin1String(key)))
            return fail(done,
                        QStringLiteral("%1 can only be chosen when a container is created").arg(QLatin1String(key)));
    oneContainer(ref, [=](QJsonObject c, QString err) {
        if (!err.isEmpty()) return fail(done, err);
        QJsonObject data;
        QJsonArray updated;
        auto bad = [&](const QString &why) { fail(done, QStringLiteral("Docker API error: ") + why); };
        struct Limit {
            const char *key, *name;
        };
        for (const Limit &l : {Limit{"cpus", "NanoCpus"},
                               {"memory", "Memory"},
                               {"memory_swap", "MemorySwap"},
                               {"cpuset_cpus", "CpusetCpus"},
                               {"cpu_shares", "CpuShares"},
                               {"blkio_weight", "BlkioWeight"}}) {
            const QString key = QLatin1String(l.key);
            if (!changes.contains(key)) continue;
            const QJsonValue raw = changes[key];
            QJsonValue value;
            QString why;
            if (key == QLatin1String("cpus")) {
                double d = 0;
                if (!py::floatFromValue(raw, &d, &why)) return bad(why);
                d *= 1e9;
                if (std::isinf(d)) return bad(QStringLiteral("cannot convert float infinity to integer"));
                if (std::isnan(d)) return bad(QStringLiteral("cannot convert float NaN to integer"));
                value = static_cast<qint64>(py::round(d, 0));
            } else if (key == QLatin1String("memory") || key == QLatin1String("memory_swap")) {
                if (!parseBytes(raw, &value, &why)) return bad(why);
            } else if (key == QLatin1String("cpuset_cpus")) {
                value = py::str(raw);
            } else {
                qint64 n = 0;
                if (!py::intFromValue(raw, &n, &why)) return bad(why);
                value = n;
            }
            if (!py::truthy(value)) continue; // 0 and "" mean "leave it as it is"
            data[QLatin1String(l.name)] = value;
            updated.append(key);
        }
        if (changes.contains(QStringLiteral("restart_policy"))) {
            QJsonObject policy{{"Name", changes["restart_policy"]}};
            qint64 retries = 0;
            const QJsonValue r = changes["restart_max_retry"];
            QString why;
            if (py::truthy(r) && !py::intFromValue(r, &retries, &why)) return bad(why);
            if (changes["restart_policy"].toString() == QLatin1String("on-failure") && retries > 0)
                policy["MaximumRetryCount"] = retries;
            data["RestartPolicy"] = policy;
            updated.append(QStringLiteral("restart_policy"));
        }
        auto finish = [=] {
            say(done, 200, QJsonObject{{"ok", true}, {"container", shortId(c)}, {"updated", updated}});
        };
        if (data.isEmpty()) return finish();
        engine::request(QStringLiteral("POST"),
                        QStringLiteral("/containers/%1/update").arg(engine::quote(c["Id"].toString())), {},
                        compact(data), 15000, [=](const Response &r) {
                            if (!r.ok()) return fail(done, apiError(r, QStringLiteral("Container %1").arg(ref)));
                            finish();
                        });
    });
}

} // namespace docker
