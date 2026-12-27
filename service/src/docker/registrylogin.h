#pragma once
// The login Docker keeps for registries, sent along with a pull.
#include <QJsonObject>
#include <QString>

namespace docker {

// The registry a repository lives on, as the SDK works it out ("nginx" and "ann/app" are Docker Hub; "ghcr.io/o/a" is
// ghcr.io); false with its words when the name is not one
bool registryOf(const QString &repository, QString *registry, QString *error);
// The login for a registry out of $DOCKER_CONFIG/config.json or ~/.docker/config.json (read again for every pull; the
// Docker library keeps the first one it read). Only the "auths" section: a credential store or helper is a program this
// service does not run. Empty when there is none.
QJsonObject registryLogin(const QString &registry);

} // namespace docker
