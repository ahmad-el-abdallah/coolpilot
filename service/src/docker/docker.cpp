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

#include <QJsonArray>
#include <QJsonObject>

namespace docker {

using api::Done;
using engine::Response;

// The request's JSON object, {} when there is none; false (and a 400 answered) when it is something else
static bool bodyObject(const QJsonValue &body, QJsonObject *out, const Done &done) {
    if (body.isNull() || body.isUndefined()) {
        *out = {};
        return true;
    }
    if (!body.isObject()) {
        fail(done, QStringLiteral("the request must be a JSON object"));
        return false;
    }
    *out = body.toObject();
    return true;
}

static void available(const Done &done) {
    engine::get(QStringLiteral("/_ping"), [done](const Response &r) { say(done, 200, QJsonObject{{"available", r.ok() && r.body.trimmed() == "OK"}}); });
}

void handle(const QString &method, const QStringList &seg, const QUrlQuery &query, const QJsonValue &body, Done done) {
    auto is = [&](const char *m) { return method == QLatin1String(m); };
    auto wrong = [&] { fail(done, QStringLiteral("method not allowed"), 405); };
    const QString what = seg.value(3);
    const int n = seg.size();
    if (what == QLatin1String("containers") && n == 4) {
        if (!is("GET")) return wrong();
        const bool all = !query.hasQueryItem(QStringLiteral("all")) || query.queryItemValue(QStringLiteral("all"), QUrl::FullyDecoded).toLower() == QLatin1String("true");
        return listContainers(all, done);
    }
    if (what == QLatin1String("containers") && n == 5) return is("GET") ? inspectContainer(seg[4], done) : wrong();
    if (what == QLatin1String("containers") && n == 6 && seg[5] == QLatin1String("details")) return is("GET") ? containerDetails(seg[4], done) : wrong();
    if (what == QLatin1String("containers") && n == 6 && seg[5] == QLatin1String("logs")) {
        if (!is("GET")) return wrong();
        qint64 tail = 100;
        if (query.hasQueryItem(QStringLiteral("tail"))) {
            QString why;
            if (!py::intFromValue(QJsonValue(query.queryItemValue(QStringLiteral("tail"), QUrl::FullyDecoded)), &tail, &why)) return fail(done, QStringLiteral("tail must be a whole number"));
        }
        if (tail < 0) return fail(done, QStringLiteral("tail must be 0 or more"));
        return containerLogs(seg[4], tail, query.queryItemValue(QStringLiteral("since"), QUrl::FullyDecoded), query.queryItemValue(QStringLiteral("until"), QUrl::FullyDecoded), done);
    }
    if (what == QLatin1String("containers") && n == 6 && seg[5] == QLatin1String("exec")) {
        if (!is("POST")) return wrong();
        QJsonObject b;
        if (!bodyObject(body, &b, done)) return;
        const QJsonValue cmd = b.contains(QStringLiteral("cmd")) ? b["cmd"] : QJsonValue(QJsonArray());
        if (!py::truthy(cmd)) return fail(done, QStringLiteral("cmd is required"));
        if (!cmd.isString() && !cmd.isArray()) return fail(done, QStringLiteral("cmd must be a list of words, or text"));
        return execInContainer(seg[4], cmd, py::truthy(b["detach"]), py::truthy(b["tty"]), b.contains(QStringLiteral("user")) ? py::str(b["user"]) : QString(), done);
    }
    if (what == QLatin1String("containers") && n == 6 && is("POST")) {
        const QString ref = seg[4], act = seg[5];
        QJsonObject b;
        if (act == QLatin1String("start") || act == QLatin1String("restart") || act == QLatin1String("pause") || act == QLatin1String("unpause")) {
            const bool restart = act == QLatin1String("restart");   // the SDK asks for a ten second wait and gives the call that much longer
            return simpleAction(ref, act, restart ? engine::Query{{QStringLiteral("t"), QStringLiteral("10")}} : engine::Query{}, restart ? 25000 : 15000, done);
        }
        if (act == QLatin1String("stop")) {
            if (!bodyObject(body, &b, done)) return;
            QJsonValue t = b.contains(QStringLiteral("timeout")) ? b["timeout"] : QJsonValue(query.hasQueryItem(QStringLiteral("timeout")) ? query.queryItemValue(QStringLiteral("timeout"), QUrl::FullyDecoded) : QStringLiteral("10"));
            qint64 secs = 0;
            QString why;
            if (!py::intFromValue(t, &secs, &why)) return fail(done, QStringLiteral("timeout must be a whole number"));
            if (secs < 0 || secs > 600) return fail(done, QStringLiteral("timeout must be 0-600"));
            return simpleAction(ref, act, {{QStringLiteral("t"), QString::number(secs)}}, 15000 + static_cast<int>(secs) * 1000, done);
        }
        if (act == QLatin1String("kill")) {
            if (!bodyObject(body, &b, done)) return;
            return simpleAction(ref, act, {{QStringLiteral("signal"), b.contains(QStringLiteral("signal")) ? py::str(b["signal"]) : QStringLiteral("SIGKILL")}}, 15000, done);
        }
        if (act == QLatin1String("remove")) {
            if (!bodyObject(body, &b, done)) return;
            const QString yes = QStringLiteral("True"), no = QStringLiteral("False");
            return simpleAction(ref, act, {{QStringLiteral("v"), py::truthy(b["volumes"]) ? yes : no}, {QStringLiteral("link"), no}, {QStringLiteral("force"), py::truthy(b["force"]) ? yes : no}}, 15000, done);
        }
        if (act == QLatin1String("restart-policy")) {
            if (!bodyObject(body, &b, done)) return;
            return setRestartPolicy(ref, b.contains(QStringLiteral("policy")) ? py::str(b["policy"]) : QStringLiteral("unless-stopped"), done);
        }
        if (act == QLatin1String("enable")) return setRestartPolicy(ref, QStringLiteral("always"), done);
        if (act == QLatin1String("disable")) return setRestartPolicy(ref, QStringLiteral("no"), done);
        if (act == QLatin1String("update")) {
            if (!bodyObject(body, &b, done)) return;
            return updateContainer(ref, b, done);
        }
    }
    if (what == QLatin1String("images") && n == 5 && seg[4] == QLatin1String("pull")) {
        if (!is("POST")) return wrong();
        QJsonObject b;
        if (!bodyObject(body, &b, done)) return;
        const QString image = b.contains(QStringLiteral("image")) ? py::str(b["image"]) : QString();
        if (image.isEmpty()) return fail(done, QStringLiteral("image is required"));
        return pullImage(image, done);
    }
    if (what == QLatin1String("images") && n == 5 && seg[4] == QLatin1String("prune")) {
        if (!is("POST")) return wrong();
        QJsonObject b;
        if (!bodyObject(body, &b, done)) return;
        if (!b["filters"].isNull() && !b["filters"].isUndefined() && !b["filters"].isObject()) return fail(done, QStringLiteral("filters must be a JSON object"));
        return pruneImages(obj(b["filters"]), done);
    }
    if (what == QLatin1String("images") && n == 6 && seg[5] == QLatin1String("remove")) {
        if (!is("POST")) return wrong();
        QJsonObject b;
        if (!bodyObject(body, &b, done)) return;
        return removeImage(seg[4], py::truthy(b["force"]), done);
    }
    if (what == QLatin1String("networks") && n == 4 && is("POST")) {
        QJsonObject b;
        if (!bodyObject(body, &b, done)) return;
        const QString name = b.contains(QStringLiteral("name")) ? py::str(b["name"]) : QString();
        if (name.isEmpty()) return fail(done, QStringLiteral("name is required"));
        return createNetwork(name, b.contains(QStringLiteral("driver")) ? py::str(b["driver"]) : QStringLiteral("bridge"), b.contains(QStringLiteral("options")) ? b["options"] : QJsonValue(QJsonObject()), done);
    }
    if (what == QLatin1String("networks") && n == 6 && is("POST")) {
        QJsonObject b;
        if (seg[5] == QLatin1String("remove")) return removeNetwork(seg[4], done);
        if (seg[5] == QLatin1String("connect") || seg[5] == QLatin1String("disconnect")) {
            if (!bodyObject(body, &b, done)) return;
            const QString container = b.contains(QStringLiteral("container_id")) ? py::str(b["container_id"]) : QString();
            if (container.isEmpty()) return fail(done, QStringLiteral("container_id is required"));
            return changeNetwork(seg[4], container, seg[5] == QLatin1String("connect"), b.contains(QStringLiteral("ip")) ? py::str(b["ip"]) : QString(), py::truthy(b["force"]), done);
        }
    }
    if (what == QLatin1String("volumes") && n == 4 && is("POST")) {
        QJsonObject b;
        if (!bodyObject(body, &b, done)) return;
        const QString name = b.contains(QStringLiteral("name")) ? py::str(b["name"]) : QString();
        if (name.isEmpty()) return fail(done, QStringLiteral("name is required"));
        return createVolume(name, b.contains(QStringLiteral("driver")) ? py::str(b["driver"]) : QStringLiteral("local"), b.contains(QStringLiteral("options")) ? b["options"] : QJsonValue(QJsonObject()), done);
    }
    if (what == QLatin1String("volumes") && n == 6 && seg[5] == QLatin1String("remove") && is("POST")) {
        QJsonObject b;
        if (!bodyObject(body, &b, done)) return;
        return removeVolume(seg[4], done);
    }
    if (what == QLatin1String("system") && n == 5 && seg[4] == QLatin1String("prune")) {
        if (!is("POST")) return wrong();
        QJsonObject b;
        if (!bodyObject(body, &b, done)) return;
        auto flagOf = [&](const char *key, bool dflt) { return b.contains(QLatin1String(key)) ? py::truthy(b[QLatin1String(key)]) : dflt; };
        return systemPrune(flagOf("containers", true), flagOf("images", true), flagOf("volumes", false), flagOf("networks", true), flagOf("builder", true), done);
    }
    if (what == QLatin1String("stats") && n == 4) return is("GET") ? containerStats(done) : wrong();
    if (what == QLatin1String("images") && n == 4) return is("GET") ? listImages(done) : wrong();
    if (what == QLatin1String("networks") && n == 4 && is("GET")) return listNetworks(done);
    if (what == QLatin1String("volumes") && n == 4 && is("GET")) return listVolumes(done);
    if ((what == QLatin1String("networks") || what == QLatin1String("volumes")) && n == 4) return wrong();
    if (what == QLatin1String("system") && n == 5 && seg[4] == QLatin1String("df")) return is("GET") ? systemDf(done) : wrong();
    if (what == QLatin1String("available") && n == 4) return is("GET") ? available(done) : wrong();
    if (what == QLatin1String("daemon") && n == 5 && seg[4] == QLatin1String("status")) return is("GET") ? say(done, 200, daemonState()) : wrong();
    if (what == QLatin1String("daemon") && n == 5) {
        if (!is("POST")) return wrong();
        static const QStringList actions{QStringLiteral("start"), QStringLiteral("stop"), QStringLiteral("enable"), QStringLiteral("disable")};
        if (!actions.contains(seg[4])) return fail(done, QStringLiteral("not found"), 404);
        const QString problem = daemonControl(seg[4]);
        if (!problem.isEmpty()) return fail(done, problem);
        QJsonObject out = daemonState();
        out["ok"] = true;
        return say(done, 200, out);
    }
    fail(done, QStringLiteral("not found"), 404);
}

}  // namespace docker
