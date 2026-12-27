#pragma once
// The Docker service itself: is it running, start and stop it, start it at boot.
#include <QJsonObject>
#include <QString>

namespace docker {

QJsonObject daemonState();
// start | stop | enable | disable: what went wrong, empty when nothing did
QString daemonControl(const QString &action);

}  // namespace docker
