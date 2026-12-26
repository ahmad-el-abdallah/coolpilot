#pragma once
// The calls: one path and method each, named exactly as in the Python service's API.
#include <QJsonValue>
#include <QString>

struct Reply {
    int status = 200;
    QJsonValue body;
};

namespace api {
// `body` is the request's JSON, or null when there is none
Reply handle(const QString &method, const QString &pathAndQuery, const QJsonValue &body);
}  // namespace api
