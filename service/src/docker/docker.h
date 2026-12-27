#pragma once
// /api/docker: containers, images, networks, volumes, disk use, clean-up and the Docker service itself.
#include "api.h"

#include <QJsonValue>
#include <QString>
#include <QStringList>
#include <QUrlQuery>

namespace docker {
// `seg` is the path split at "/" ("", "api", "docker", ...). Answers through `done`, now or later.
void handle(const QString &method, const QStringList &seg, const QUrlQuery &query, const QJsonValue &body,
            api::Done done);
} // namespace docker
