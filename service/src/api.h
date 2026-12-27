#pragma once
// The calls: one path and method each (docs/architecture.md). The window, the command and the bar depend on their
// names: never rename one.
#include <QJsonValue>
#include <QString>

#include <functional>

struct Reply {
    int status = 200;
    QJsonValue body;
};

namespace api {
using Done = std::function<void(const Reply &)>;
// The same, for calls that wait on something (Docker): `done` is called once, possibly later, from the event loop
void handleAsync(const QString &method, const QString &pathAndQuery, const QJsonValue &body, Done done);
// `body` is the request's JSON, or null when there is none
Reply handle(const QString &method, const QString &pathAndQuery, const QJsonValue &body);
} // namespace api
