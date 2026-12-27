#include "docker/networks.h"

#include "api.h"
#include "base/pyformat.h"
#include "docker/answers.h"
#include "docker/engine.h"

#include <QJsonArray>
#include <QJsonObject>

namespace docker {

namespace {

using api::Done;
using engine::Response;

void oneNetwork(const QString &ref, std::function<void(QJsonObject, const Response &)> done) {
    engine::get(QStringLiteral("/networks/%1").arg(engine::quote(ref)),
                [done](const Response &r) { done(r.ok() ? obj(r.json()) : QJsonObject(), r); });
}

} // namespace

void listNetworks(const Done &done) {
    engine::get(QStringLiteral("/networks"),
                [done](const Response &r) {
                    if (!r.ok()) return fail(done, QStringLiteral("Failed to list networks: ") + r.failure());
                    QJsonArray rows;
                    for (const QJsonValue &nv : r.json().toArray()) {
                        const QJsonObject n = nv.toObject();
                        QJsonArray containers;
                        for (const QString &k : obj(get(n, "Containers", QJsonObject())).keys()) containers.append(k);
                        rows.append(QJsonObject{{"id", n["Id"].toString().left(12)},
                                                {"name", get(n, "Name", QString())},
                                                {"driver", get(n, "Driver", QString())},
                                                {"scope", get(n, "Scope", QString())},
                                                {"containers", containers}});
                    }
                    say(done, 200, rows);
                },
                {{QStringLiteral("filters"), QStringLiteral("{}")}});
}

void listVolumes(const Done &done) {
    engine::get(QStringLiteral("/volumes"), [done](const Response &r) {
        if (!r.ok()) return fail(done, QStringLiteral("Failed to list volumes: ") + r.failure());
        const QJsonArray vols = obj(r.json())["Volumes"].toArray();
        std::vector<std::pair<QString, engine::Query>> gets;
        for (const QJsonValue &v : vols)
            gets.push_back({QStringLiteral("/volumes/%1").arg(engine::quote(v.toObject()["Name"].toString())), {}});
        engine::all(gets, [done, vols](std::vector<Response> answers) {
            QJsonArray rows;
            for (int i = 0; i < vols.size(); ++i) {
                const QJsonObject v = vols[i].toObject();
                double size = 0; // the size is a bonus: whatever goes wrong looking it up, the volume is still listed
                if (answers[i].ok()) {
                    const QJsonObject usage = obj(answers[i].json())["UsageData"].toObject();
                    if (usage.contains(QStringLiteral("Size"))) size = usage["Size"].toDouble();
                }
                rows.append(QJsonObject{{"name", v["Name"]},
                                        {"driver", get(v, "Driver", QString())},
                                        {"mountpoint", get(v, "Mountpoint", QString())},
                                        {"size_mb", py::round(size / 1024 / 1024, 1)}});
            }
            say(done, 200, rows);
        });
    });
}

void createNetwork(const QString &name, const QString &driver, const QJsonValue &options, const Done &done) {
    auto problem = [done](const QString &why) { fail(done, QStringLiteral("Docker create network failed: ") + why); };
    if (py::truthy(options) && !options.isObject()) return problem(QStringLiteral("options must be a dictionary"));
    const QByteArray payload = compact(QJsonObject{
        {"Name", name}, {"Driver", driver}, {"Options", py::truthy(options) ? options : QJsonValue(QJsonObject())}});
    engine::request(
        QStringLiteral("POST"), QStringLiteral("/networks/create"), {}, payload, 15000, [=](const Response &made) {
            if (!made.ok()) return problem(made.failure());
            const QString id = obj(made.json())["Id"].toString();
            engine::get(QStringLiteral("/networks/%1").arg(engine::quote(id)), [=](const Response &r) {
                if (!r.ok()) return problem(r.failure());
                say(done, 200,
                    QJsonObject{{"ok", true}, {"id", obj(r.json())["Id"].toString().left(12)}, {"name", name}});
            });
        });
}

void removeNetwork(const QString &ref, const Done &done) {
    oneNetwork(ref, [=](QJsonObject n, const Response &found) {
        if (!found.ok()) return fail(done, apiError(found, QStringLiteral("Network %1").arg(ref)));
        engine::request(QStringLiteral("DELETE"), QStringLiteral("/networks/%1").arg(engine::quote(n["Id"].toString())),
                        {}, {}, 15000, [=](const Response &r) {
                            if (!r.ok()) return fail(done, apiError(r, QStringLiteral("Network %1").arg(ref)));
                            say(done, 200, QJsonObject{{"ok", true}, {"network", ref}});
                        });
    });
}

// Connect or disconnect: a 404 is the Docker library's own words, with no prefix; anything else gets "Docker API error:
// "
void changeNetwork(const QString &networkRef, const QString &containerRef, bool connect, const QString &ip, bool force,
                   const Done &done) {
    auto problem = [done](const Response &r) {
        const QString words = r.failure();
        fail(done, r.status == 404 || words.contains(QLatin1String("404"))
                       ? words
                       : QStringLiteral("Docker API error: ") + words);
    };
    oneNetwork(networkRef, [=](QJsonObject n, const Response &found) {
        if (!found.ok()) return problem(found);
        engine::get(QStringLiteral("/containers/%1/json").arg(engine::quote(containerRef)), [=](const Response &c) {
            if (!c.ok()) return problem(c);
            QJsonObject payload{{"Container", obj(c.json())["Id"]}};
            if (connect)
                payload["EndpointConfig"] =
                    ip.isEmpty() ? QJsonObject() : QJsonObject{{"IPAMConfig", QJsonObject{{"IPv4Address", ip}}}};
            else if (force)
                payload["Force"] = true;
            engine::request(QStringLiteral("POST"),
                            QStringLiteral("/networks/%1/%2")
                                .arg(engine::quote(n["Id"].toString()),
                                     connect ? QStringLiteral("connect") : QStringLiteral("disconnect")),
                            {}, compact(payload), 15000, [=](const Response &r) {
                                if (!r.ok()) return problem(r);
                                say(done, 200,
                                    QJsonObject{{"ok", true}, {"network", networkRef}, {"container", containerRef}});
                            });
        });
    });
}

void createVolume(const QString &name, const QString &driver, const QJsonValue &options, const Done &done) {
    auto problem = [done](const QString &why) { fail(done, QStringLiteral("Docker create volume failed: ") + why); };
    if (py::truthy(options) && !options.isObject()) return problem(QStringLiteral("driver_opts must be a dictionary"));
    const QByteArray payload = compact(QJsonObject{
        {"Name", name}, {"Driver", driver}, {"DriverOpts", py::truthy(options) ? options : QJsonValue(QJsonObject())}});
    engine::request(QStringLiteral("POST"), QStringLiteral("/volumes/create"), {}, payload, 15000,
                    [=](const Response &r) {
                        if (!r.ok()) return problem(r.failure());
                        say(done, 200, QJsonObject{{"ok", true}, {"name", name}});
                    });
}

void removeVolume(const QString &name, const Done &done) {
    const QString path = QStringLiteral("/volumes/%1").arg(engine::quote(name));
    engine::get(path, [=](const Response &found) {
        if (!found.ok()) return fail(done, apiError(found, QStringLiteral("Volume %1").arg(name)));
        engine::request(QStringLiteral("DELETE"), path, {}, {}, 15000, [=](const Response &r) {
            if (!r.ok()) return fail(done, apiError(r, QStringLiteral("Volume %1").arg(name)));
            say(done, 200, QJsonObject{{"ok", true}, {"volume", name}});
        });
    });
}

} // namespace docker
