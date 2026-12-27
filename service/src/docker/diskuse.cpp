#include "docker/diskuse.h"

#include "api.h"
#include "docker/answers.h"
#include "docker/engine.h"
#include "docker/images.h"

#include <QJsonArray>
#include <QJsonObject>

#include <memory>

namespace docker {

namespace {

using api::Done;
using engine::Response;

struct Prune {
    QJsonObject out{{"ok", true}, {"containers_deleted", QJsonArray()}, {"images_deleted", QJsonArray()}};
    double reclaimed = 0;
    QStringList steps;
    int next = 0;
};

void pruneStep(std::shared_ptr<Prune> p, const Done &done) {
    if (p->next >= p->steps.size()) {
        p->out["space_reclaimed"] = p->reclaimed;
        return say(done, 200, p->out);
    }
    const QString step = p->steps[p->next++];
    engine::Query q;
    if (step == QLatin1String("images"))
        q.append({QStringLiteral("filters"), QString::fromUtf8(convertFilters({{"dangling", false}}))});
    engine::request(QStringLiteral("POST"), QStringLiteral("/%1/prune").arg(step), q, {}, 15000,
                    [=](const Response &r) {
                        if (!r.ok()) return fail(done, QStringLiteral("Docker system prune failed: ") + r.failure());
                        const QJsonObject o = obj(r.json());
                        if (step == QLatin1String("containers"))
                            p->out["containers_deleted"] = orElse(get(o, "ContainersDeleted"), QJsonArray());
                        if (step == QLatin1String("images"))
                            p->out["images_deleted"] = orElse(get(o, "ImagesDeleted"), QJsonArray());
                        if (step != QLatin1String("networks"))
                            p->reclaimed += orElse(get(o, "SpaceReclaimed", 0), 0).toDouble();
                        pruneStep(p, done);
                    });
}

} // namespace

void systemDf(const Done &done) {
    engine::get(QStringLiteral("/system/df"), [done](const Response &r) {
        if (!r.ok()) return fail(done, QStringLiteral("Docker system df failed: ") + r.failure());
        const QJsonObject df = obj(r.json());
        const QJsonArray images = df["Images"].toArray(), containers = df["Containers"].toArray(),
                         volumes = df["Volumes"].toArray(), cache = df["BuildCache"].toArray();
        double imageSum = 0, containerSum = 0, volumeSum = 0, cacheSum = 0;
        for (const QJsonValue &i : images) imageSum += i.toObject()["Size"].toDouble();
        for (const QJsonValue &c : containers) containerSum += c.toObject()["SizeRw"].toDouble();
        for (const QJsonValue &v : volumes) volumeSum += v.toObject()["UsageData"].toObject()["Size"].toDouble();
        for (const QJsonValue &b : cache) cacheSum += b.toObject()["Size"].toDouble();
        say(done, 200,
            QJsonObject{{"images_size", df["LayersSize"].toDouble() != 0 ? df["LayersSize"].toDouble() : imageSum},
                        {"containers_size", containerSum},
                        {"volumes_size", volumeSum},
                        {"build_cache_size", cacheSum},
                        {"images", images.size()},
                        {"containers", containers.size()},
                        {"volumes", volumes.size()},
                        {"build_cache", cache.size()}});
    });
}

void systemPrune(bool containers, bool images, bool volumes, bool networks, bool builder, const Done &done) {
    auto p = std::make_shared<Prune>();
    if (containers) p->steps << QStringLiteral("containers");
    if (images) p->steps << QStringLiteral("images");
    if (networks) p->steps << QStringLiteral("networks");
    if (volumes) p->steps << QStringLiteral("volumes");
    if (builder) p->steps << QStringLiteral("build");
    pruneStep(p, done);
}

} // namespace docker
