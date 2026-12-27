#include "docker/docker.h"

#include "api.h"
#include "base/pyformat.h"
#include "docker/answers.h"
#include "docker/containers.h"
#include "docker/daemon.h"
#include "docker/diskuse.h"
#include "docker/engine.h"
#include "docker/exec.h"
#include "docker/images.h"
#include "docker/networks.h"
#include "docker/stats.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>

namespace docker {

using api::Done;
using engine::Response;

namespace {

struct Request {
    QString method;
    QStringList seg; // "", "api", "docker", the resource, ...
    QUrlQuery query;
    QJsonValue body;
    Done done;

    bool is(const char *m) const { return method == QLatin1String(m); }
    // /api/docker/<resource>
    bool isResource() const { return seg.size() == 4; }
    // /api/docker/<resource>/<name>
    bool isSub(const char *name) const { return seg.size() == 5 && seg[4] == QLatin1String(name); }
    // /api/docker/<resource>/<id>/<name>
    bool isAction(const char *name) const { return seg.size() == 6 && seg[5] == QLatin1String(name); }
    QString id() const { return seg.value(4); }
    QString queryText(const char *name) const { return query.queryItemValue(QLatin1String(name), QUrl::FullyDecoded); }
};

// The body's value as text or as yes/no, or the fallback when the key isn't there
QString textField(const QJsonObject &body, const char *key, const QString &fallback = QString()) {
    return py::str(get(body, key, fallback));
}
bool flagField(const QJsonObject &body, const char *key, bool fallback) { return py::truthy(get(body, key, fallback)); }

void notFound(const Request &r) { fail(r.done, QStringLiteral("not found"), 404); }
void wrongMethod(const Request &r) { fail(r.done, QStringLiteral("method not allowed"), 405); }

// The request's JSON object, {} when there is none; false (and a 400 answered) when it is something else
bool readBody(const Request &r, QJsonObject *out) {
    if (r.body.isNull() || r.body.isUndefined()) {
        *out = {};
        return true;
    }
    if (!r.body.isObject()) {
        fail(r.done, QStringLiteral("the request must be a JSON object"));
        return false;
    }
    *out = r.body.toObject();
    return true;
}

void logCall(const Request &r) {
    if (!r.is("GET")) return wrongMethod(r);
    qint64 tail = 100;
    if (r.query.hasQueryItem(QStringLiteral("tail"))) {
        QString why;
        if (!py::intFromValue(QJsonValue(r.queryText("tail")), &tail, &why))
            return fail(r.done, QStringLiteral("tail must be a whole number"));
    }
    if (tail < 0) return fail(r.done, QStringLiteral("tail must be 0 or more"));
    containerLogs(r.id(), tail, r.queryText("since"), r.queryText("until"), r.done);
}

void execCall(const Request &r) {
    if (!r.is("POST")) return wrongMethod(r);
    QJsonObject b;
    if (!readBody(r, &b)) return;
    const QJsonValue cmd = get(b, "cmd", QJsonArray());
    if (!py::truthy(cmd)) return fail(r.done, QStringLiteral("cmd is required"));
    if (!cmd.isString() && !cmd.isArray()) return fail(r.done, QStringLiteral("cmd must be a list of words, or text"));
    execInContainer(r.id(), cmd, py::truthy(b["detach"]), py::truthy(b["tty"]), textField(b, "user"), r.done);
}

void stopCall(const Request &r, const QJsonObject &body) {
    const QString fromQuery =
        r.query.hasQueryItem(QStringLiteral("timeout")) ? r.queryText("timeout") : QStringLiteral("10");
    qint64 secs = 0;
    QString why;
    if (!py::intFromValue(get(body, "timeout", fromQuery), &secs, &why))
        return fail(r.done, QStringLiteral("timeout must be a whole number"));
    if (secs < 0 || secs > 600) return fail(r.done, QStringLiteral("timeout must be 0-600"));
    simpleAction(r.id(), QStringLiteral("stop"), {{QStringLiteral("t"), QString::number(secs)}},
                 15000 + static_cast<int>(secs) * 1000, r.done);
}

// POST /api/docker/containers/<id>/<action>
void containerAction(const Request &r) {
    const QString ref = r.id(), action = r.seg[5];
    if (r.isAction("start") || r.isAction("pause") || r.isAction("unpause"))
        return simpleAction(ref, action, {}, 15000, r.done);
    // the SDK asks for a ten second wait and gives the call that much longer
    if (r.isAction("restart"))
        return simpleAction(ref, action, {{QStringLiteral("t"), QStringLiteral("10")}}, 25000, r.done);
    if (r.isAction("enable")) return setRestartPolicy(ref, QStringLiteral("always"), r.done);
    if (r.isAction("disable")) return setRestartPolicy(ref, QStringLiteral("no"), r.done);

    static const QStringList withBody{QStringLiteral("stop"), QStringLiteral("kill"), QStringLiteral("remove"),
                                      QStringLiteral("restart-policy"), QStringLiteral("update")};
    if (!withBody.contains(action)) return notFound(r);
    QJsonObject b;
    if (!readBody(r, &b)) return;
    if (r.isAction("stop")) return stopCall(r, b);
    if (r.isAction("kill"))
        return simpleAction(ref, action,
                            {{QStringLiteral("signal"), textField(b, "signal", QStringLiteral("SIGKILL"))}}, 15000,
                            r.done);
    if (r.isAction("remove"))
        return simpleAction(ref, action,
                            {{QStringLiteral("v"), flag(py::truthy(b["volumes"]))},
                             {QStringLiteral("link"), flag(false)},
                             {QStringLiteral("force"), flag(py::truthy(b["force"]))}},
                            15000, r.done);
    if (r.isAction("restart-policy"))
        return setRestartPolicy(ref, textField(b, "policy", QStringLiteral("unless-stopped")), r.done);
    updateContainer(ref, b, r.done);
}

void containerCalls(const Request &r) {
    if (r.isResource()) {
        if (!r.is("GET")) return wrongMethod(r);
        return listContainers(!r.query.hasQueryItem(QStringLiteral("all")) ||
                                  r.queryText("all").toLower() == QLatin1String("true"),
                              r.done);
    }
    if (r.seg.size() == 5) return r.is("GET") ? inspectContainer(r.id(), r.done) : wrongMethod(r);
    if (r.isAction("details")) return r.is("GET") ? containerDetails(r.id(), r.done) : wrongMethod(r);
    if (r.isAction("logs")) return logCall(r);
    if (r.isAction("exec")) return execCall(r);
    if (r.seg.size() == 6 && r.is("POST")) return containerAction(r);
    notFound(r);
}

void imageCalls(const Request &r) {
    if (r.isResource()) return r.is("GET") ? listImages(r.done) : wrongMethod(r);
    if (!r.isSub("pull") && !r.isSub("prune") && !r.isAction("remove")) return notFound(r);
    if (!r.is("POST")) return wrongMethod(r);
    QJsonObject b;
    if (!readBody(r, &b)) return;
    if (r.isSub("pull")) {
        const QString image = textField(b, "image");
        return image.isEmpty() ? fail(r.done, QStringLiteral("image is required")) : pullImage(image, r.done);
    }
    if (r.isSub("prune")) {
        const QJsonValue filters = b["filters"];
        if (!filters.isNull() && !filters.isUndefined() && !filters.isObject())
            return fail(r.done, QStringLiteral("filters must be a JSON object"));
        return pruneImages(obj(filters), r.done);
    }
    removeImage(r.id(), py::truthy(b["force"]), r.done);
}

void networkCalls(const Request &r) {
    if (r.isResource() && r.is("GET")) return listNetworks(r.done);
    if (r.isResource() && !r.is("POST")) return wrongMethod(r);
    if (r.isAction("remove") && r.is("POST")) return removeNetwork(r.id(), r.done);
    const bool connecting = r.isAction("connect");
    if (!r.isResource() && !(r.is("POST") && (connecting || r.isAction("disconnect")))) return notFound(r);
    QJsonObject b;
    if (!readBody(r, &b)) return;
    if (r.isResource()) {
        const QString name = textField(b, "name");
        if (name.isEmpty()) return fail(r.done, QStringLiteral("name is required"));
        return createNetwork(name, textField(b, "driver", QStringLiteral("bridge")), get(b, "options", QJsonObject()),
                             r.done);
    }
    const QString container = textField(b, "container_id");
    if (container.isEmpty()) return fail(r.done, QStringLiteral("container_id is required"));
    changeNetwork(r.id(), container, connecting, textField(b, "ip"), py::truthy(b["force"]), r.done);
}

void volumeCalls(const Request &r) {
    if (r.isResource() && r.is("GET")) return listVolumes(r.done);
    if (r.isResource() && !r.is("POST")) return wrongMethod(r);
    if (!r.isResource() && !(r.is("POST") && r.isAction("remove"))) return notFound(r);
    QJsonObject b;
    if (!readBody(r, &b)) return;
    if (!r.isResource()) return removeVolume(r.id(), r.done);
    const QString name = textField(b, "name");
    if (name.isEmpty()) return fail(r.done, QStringLiteral("name is required"));
    createVolume(name, textField(b, "driver", QStringLiteral("local")), get(b, "options", QJsonObject()), r.done);
}

void systemCalls(const Request &r) {
    if (r.isSub("df")) return r.is("GET") ? systemDf(r.done) : wrongMethod(r);
    if (!r.isSub("prune")) return notFound(r);
    if (!r.is("POST")) return wrongMethod(r);
    QJsonObject b;
    if (!readBody(r, &b)) return;
    systemPrune(flagField(b, "containers", true), flagField(b, "images", true), flagField(b, "volumes", false),
                flagField(b, "networks", true), flagField(b, "builder", true), r.done);
}

void statsCalls(const Request &r) {
    if (!r.isResource()) return notFound(r);
    r.is("GET") ? containerStats(r.done) : wrongMethod(r);
}

void availableCalls(const Request &r) {
    if (!r.isResource()) return notFound(r);
    if (!r.is("GET")) return wrongMethod(r);
    engine::get(QStringLiteral("/_ping"), [done = r.done](const Response &answer) {
        say(done, 200, QJsonObject{{"available", answer.ok() && answer.body.trimmed() == "OK"}});
    });
}

void daemonCalls(const Request &r) {
    if (r.seg.size() != 5) return notFound(r);
    if (r.isSub("status")) return r.is("GET") ? say(r.done, 200, daemonState()) : wrongMethod(r);
    if (!r.is("POST")) return wrongMethod(r);
    static const QStringList actions{QStringLiteral("start"), QStringLiteral("stop"), QStringLiteral("enable"),
                                     QStringLiteral("disable")};
    if (!actions.contains(r.seg[4])) return notFound(r);
    const QString problem = daemonControl(r.seg[4]);
    if (!problem.isEmpty()) return fail(r.done, problem);
    QJsonObject out = daemonState();
    out["ok"] = true;
    say(r.done, 200, out);
}

} // namespace

void handle(const QString &method, const QStringList &seg, const QUrlQuery &query, const QJsonValue &body, Done done) {
    using Calls = void (*)(const Request &);
    static const QHash<QString, Calls> resources{
        {"containers", containerCalls}, {"images", imageCalls}, {"networks", networkCalls},    {"volumes", volumeCalls},
        {"system", systemCalls},        {"stats", statsCalls},  {"available", availableCalls}, {"daemon", daemonCalls}};
    const Request r{method, seg, query, body, std::move(done)};
    const Calls calls = resources.value(seg.value(3));
    calls ? calls(r) : notFound(r);
}

} // namespace docker
