#include "docker/registrylogin.h"

#include "docker/answers.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>

namespace docker {

namespace {

QString hostOf(QString url) {
    url.replace(QLatin1String("http://"), QString()).replace(QLatin1String("https://"), QString());
    return url.section(QLatin1Char('/'), 0, 0);
}

QString
indexName(const QString &name) { // docker.utils: "https://index.docker.io/v1/" and "index.docker.io" are "docker.io"
    const QString host = hostOf(name);
    return host == QLatin1String("index.docker.io") ? QStringLiteral("docker.io") : host;
}

} // namespace

bool registryOf(const QString &repository, QString *registry, QString *error) {
    if (repository.contains(QLatin1String("://"))) {
        *error = QStringLiteral("Repository name cannot contain a scheme (%1)").arg(repository);
        return false;
    }
    const int slash = repository.indexOf(QLatin1Char('/'));
    QString index = QStringLiteral("docker.io");
    if (slash >= 0) {
        const QString first = repository.left(slash);
        if (first.contains(QLatin1Char('.')) || first.contains(QLatin1Char(':')) || first == QLatin1String("localhost"))
            index = first;
    }
    if (index.startsWith(QLatin1Char('-')) || index.endsWith(QLatin1Char('-'))) {
        *error = QStringLiteral("Invalid index name (%1). Cannot begin or end with a hyphen.").arg(index);
        return false;
    }
    *registry = indexName(index);
    return true;
}

QJsonObject registryLogin(const QString &registry) {
    QStringList paths;
    const QString dir = qEnvironmentVariable("DOCKER_CONFIG");
    if (!dir.isEmpty()) paths << dir + QStringLiteral("/config.json");
    paths << QDir::homePath() + QStringLiteral("/.docker/config.json");
    QJsonObject auths;
    for (const QString &path : paths) {
        QFile f(path);
        if (!QFileInfo::exists(path) || !f.open(QIODevice::ReadOnly)) continue;
        auths = QJsonDocument::fromJson(f.readAll()).object()["auths"].toObject();
        break;
    }
    auto entryOf = [](const QString &key, const QJsonObject &entry) -> QJsonObject {
        if (entry.contains(QStringLiteral("identitytoken"))) return {{"IdentityToken", entry["identitytoken"]}};
        if (!entry.contains(QStringLiteral("auth"))) return {}; // "look in the credential store"
        const QByteArray plain = QByteArray::fromBase64(entry["auth"].toString().toLatin1());
        const int colon = plain.indexOf(':');
        if (colon < 0) return {};
        return {{"username", QString::fromUtf8(plain.left(colon))},
                {"password", QString::fromUtf8(plain.mid(colon + 1))},
                {"email", get(entry, "email")},
                {"serveraddress", key}};
    };
    if (auths.contains(registry)) return entryOf(registry, auths[registry].toObject());
    for (auto it = auths.begin(); it != auths.end(); ++it)
        if (indexName(it.key()) == registry) return entryOf(it.key(), it.value().toObject());
    return {};
}

} // namespace docker
