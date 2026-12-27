#include "docker/images.h"

#include "api.h"
#include "base/pyformat.h"
#include "docker/answers.h"
#include "docker/engine.h"
#include "docker/registrylogin.h"

#include <QJsonArray>
#include <QJsonObject>

namespace docker {

namespace {

using api::Done;
using engine::Response;

QString imageShortId(const QString &id) { return id.startsWith(QLatin1String("sha256:")) ? id.left(19) : id.left(12); }

} // namespace

void listImages(const Done &done) {
    engine::get(QStringLiteral("/images/json"),
                [done](const Response &list) {
                    if (!list.ok()) return fail(done, QStringLiteral("Failed to list images: ") + list.failure());
                    std::vector<std::pair<QString, engine::Query>> gets;
                    for (const QJsonValue &i : list.json().toArray())
                        gets.push_back(
                            {QStringLiteral("/images/%1/json").arg(engine::quote(i.toObject()["Id"].toString())), {}});
                    engine::all(gets, [done](std::vector<Response> answers) {
                        QJsonArray rows;
                        for (const Response &r : answers) {
                            if (!r.ok()) return fail(done, QStringLiteral("Failed to list images: ") + r.failure());
                            const QJsonObject a = r.json().toObject();
                            // a missing RepoTags is one untagged row; an empty list is no row at all
                            const QJsonArray tags = a.contains(QStringLiteral("RepoTags"))
                                                        ? a["RepoTags"].toArray()
                                                        : QJsonArray{QStringLiteral("<none>:<none>")};
                            for (const QJsonValue &tag : tags)
                                rows.append(
                                    QJsonObject{{"id", imageShortId(a["Id"].toString())},
                                                {"repo_tags", QJsonArray{tag}},
                                                {"size_mb", py::round(get(a, "Size", 0).toDouble() / 1024 / 1024, 1)},
                                                {"created", shortTime(get(a, "Created", QString()))}});
                        }
                        say(done, 200, rows);
                    });
                },
                {{QStringLiteral("only_ids"), QStringLiteral("0")}, {QStringLiteral("all"), QStringLiteral("0")}});
}

QByteArray convertFilters(const QJsonObject &filters) {
    QJsonObject out;
    for (auto it = filters.begin(); it != filters.end(); ++it) {
        QJsonValue v = it.value();
        if (v.isBool()) v = v.toBool() ? QStringLiteral("true") : QStringLiteral("false");
        const QJsonArray items = v.isArray() ? v.toArray() : QJsonArray{v};
        QJsonArray strings;
        for (const QJsonValue &item : items) strings.append(item.isString() ? item.toString() : py::str(item));
        out[it.key()] = strings;
    }
    return compact(out);
}

void pullImage(const QString &image, const Done &done) {
    auto problem = [done](const Response &r) { fail(done, QStringLiteral("Docker pull failed: ") + r.failure()); };
    // docker.utils.parse_repository_tag: name@digest, name:tag (a colon before a slash is a registry's port), or just a
    // name
    QString repository = image, tag;
    const int at = image.lastIndexOf(QLatin1Char('@'));
    const int colon = image.lastIndexOf(QLatin1Char(':'));
    if (at >= 0) {
        repository = image.left(at);
        tag = image.mid(at + 1);
    } else if (colon >= 0 && !image.mid(colon + 1).contains(QLatin1Char('/'))) {
        repository = image.left(colon);
        tag = image.mid(colon + 1);
    }
    if (tag.isEmpty()) tag = QStringLiteral("latest");
    QString registry, why;
    if (!registryOf(repository, &registry, &why)) return fail(done, QStringLiteral("Docker pull failed: ") + why);
    engine::Headers headers;
    const QJsonObject login = registryLogin(registry);
    if (!login.isEmpty()) headers.append({"X-Registry-Auth", compact(login).toBase64(QByteArray::Base64UrlEncoding)});
    engine::request(
        QStringLiteral("POST"), QStringLiteral("/images/create"),
        {{QStringLiteral("tag"), tag}, {QStringLiteral("fromImage"), repository}}, {}, 15000,
        [=](const Response &pulled) {
            if (!pulled.ok()) return problem(pulled);
            // the progress it streams says nothing the next call does not: is the image there now
            const QString ref = repository +
                                (tag.startsWith(QLatin1String("sha256:")) ? QStringLiteral("@") : QStringLiteral(":")) +
                                tag;
            engine::get(QStringLiteral("/images/%1/json").arg(engine::quote(ref)), [=](const Response &r) {
                if (!r.ok()) return problem(r);
                say(done, 200, QJsonObject{{"ok", true}, {"image", image}});
            });
        },
        headers);
}

void removeImage(const QString &ref, bool force, const Done &done) {
    engine::request(QStringLiteral("DELETE"), QStringLiteral("/images/%1").arg(engine::quote(ref)),
                    {{QStringLiteral("force"), flag(force)}, {QStringLiteral("noprune"), flag(false)}}, {}, 15000,
                    [=](const Response &r) {
                        if (!r.ok()) return fail(done, apiError(r, QStringLiteral("Image %1").arg(ref)));
                        say(done, 200, QJsonObject{{"ok", true}, {"image", ref}});
                    });
}

void pruneImages(const QJsonObject &filters, const Done &done) {
    engine::request(QStringLiteral("POST"), QStringLiteral("/images/prune"),
                    {{QStringLiteral("filters"), QString::fromUtf8(convertFilters(filters))}}, {}, 15000,
                    [=](const Response &r) {
                        if (!r.ok()) return fail(done, QStringLiteral("Docker API error: ") + r.failure());
                        const QJsonObject o = obj(r.json());
                        say(done, 200,
                            QJsonObject{{"ok", true},
                                        {"deleted", get(o, "ImagesDeleted", QJsonArray())},
                                        {"space_reclaimed", get(o, "SpaceReclaimed", 0)}});
                    });
}

} // namespace docker
