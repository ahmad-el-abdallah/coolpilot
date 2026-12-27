#pragma once
// Networks and volumes: listing, creating, removing, connecting a container to a network.
#include "api.h"

#include <QJsonValue>
#include <QString>

namespace docker {

void listNetworks(const api::Done &done);
void createNetwork(const QString &name, const QString &driver, const QJsonValue &options, const api::Done &done);
void removeNetwork(const QString &ref, const api::Done &done);
void changeNetwork(const QString &networkRef, const QString &containerRef, bool connect, const QString &ip, bool force,
                   const api::Done &done);

void listVolumes(const api::Done &done);
void createVolume(const QString &name, const QString &driver, const QJsonValue &options, const api::Done &done);
void removeVolume(const QString &name, const api::Done &done);

} // namespace docker
