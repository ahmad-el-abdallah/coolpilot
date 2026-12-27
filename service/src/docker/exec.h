#pragma once
// A container's logs, and running a command inside one.
#include "api.h"

#include <QJsonValue>
#include <QString>

namespace docker {

void containerLogs(const QString &ref, qint64 tail, const QString &since, const QString &until, const api::Done &done);
void execInContainer(const QString &ref, const QJsonValue &cmd, bool detach, bool tty, const QString &user,
                     const api::Done &done);

} // namespace docker
