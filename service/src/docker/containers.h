#pragma once
// Containers: listing them, everything about one, start/stop/pause/kill/remove, the restart policy and the limits.
#include "api.h"
#include "docker/engine.h"

#include <QJsonObject>
#include <QList>
#include <QString>

#include <functional>

namespace docker {

QString shortId(const QJsonObject &attrs);
QString containerName(const QJsonObject &attrs);
// The containers the Engine lists, each looked at one by one (what the SDK does); `done(objects, error)`
void inspectAll(bool all, std::function<void(QList<QJsonObject>, QString)> done);
// One container as the SDK's containers.get() gives it, or the words for why not
void oneContainer(const QString &ref, std::function<void(QJsonObject, QString)> done);

void listContainers(bool all, const api::Done &done);
void inspectContainer(const QString &ref, const api::Done &done);
void containerDetails(const QString &ref, const api::Done &done);
void simpleAction(const QString &ref, const QString &action, const engine::Query &query, int idleMs,
                  const api::Done &done);
void setRestartPolicy(const QString &ref, const QString &policy, const api::Done &done);
void updateContainer(const QString &ref, const QJsonObject &changes, const api::Done &done);

} // namespace docker
