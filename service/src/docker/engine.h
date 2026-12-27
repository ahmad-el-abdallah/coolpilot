#pragma once
// The Docker Engine's HTTP API over its Unix socket, without waiting: every call answers later, from the event loop, so
// a slow pull or a container that takes ten seconds to stop never stops the service answering the window.
#include <QByteArray>
#include <QJsonValue>
#include <QList>
#include <QPair>
#include <QString>

#include <functional>
#include <vector>

namespace engine {

struct Response {
    int status = 0; // 0: there was no answer, `error` says why
    QByteArray body;
    QString error;
    bool ok() const { return status >= 200 && status < 400; } // as requests: only 4xx and 5xx fail (304: already so)
    QJsonValue json() const;                                  // the body as JSON; Undefined when it isn't
    QString reason() const;  // the Engine's own words ({"message": ...}), or the body's text
    QString failure() const; // one line for the person: why this call did not work
};
using Done = std::function<void(const Response &)>;
using Query = QList<QPair<QString, QString>>;
using Headers = QList<QPair<QByteArray, QByteArray>>;

// The socket DOCKER_HOST names (unix://...), /var/run/docker.sock when it is not set
QString socketPath();
// `idleMs`: how long the Engine may stay silent before the call is given up (the SDK's timeout is 15 s per read)
void request(const QString &method, const QString &path, const Query &query, const QByteArray &body, int idleMs,
             Done done, const Headers &headers = {});
inline void get(const QString &path, Done done, const Query &query = {}) {
    request(QStringLiteral("GET"), path, query, {}, 15000, std::move(done));
}
// Several calls at once; `done` gets the answers in the order asked
void all(const std::vector<std::pair<QString, Query>> &gets, std::function<void(std::vector<Response>)> done);
// A name or id as it goes into a URL path (the SDK quotes everything but "/" and ":")
QString quote(const QString &s);

} // namespace engine
