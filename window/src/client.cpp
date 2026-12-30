#include "client.h"

#include "usertools.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QProcess>
#include <QTimer>

#include <memory>

Client::Client(const QString &socket, QObject *parent) : QObject(parent), m_socket(socket) {}

QString Client::defaultSocket() {
    const QString given = qEnvironmentVariable("COOLPILOT_SOCKET");
    return given.isEmpty() ? QStringLiteral("/run/coolpilot/socket") : given;
}

QString Client::notRunning(const QString &why) const {
    return QStringLiteral("CoolPilot isn't running (%1: %2)").arg(m_socket, why);
}

void Client::get(const QString &path, QObject *context, Done done, int timeoutMs) {
    send("GET", path, {}, context, done, timeoutMs);
}

void Client::post(const QString &path, const QJsonObject &body, QObject *context, Done done, int timeoutMs) {
    send("POST", path, QJsonDocument(body).toJson(QJsonDocument::Compact), context, done, timeoutMs);
}

// One connection for each request: the service answers a connection's requests in order, so a pull or a stop
// that takes a minute would otherwise hold up every poll behind it.
void Client::sendSocket(const QByteArray &method, const QString &path, const QByteArray &body, QObject *context,
                        const Done &done, int timeoutMs) {
    QPointer<QObject> alive(context);
    auto *socket = new QLocalSocket(this);
    auto *timer = new QTimer(socket);
    timer->setSingleShot(true);
    auto answer = std::make_shared<QByteArray>();
    auto over = std::make_shared<bool>(false);
    auto finish = [=](const QJsonValue &data, const QString &error) {
        if (*over) return;
        *over = true;
        socket->disconnect();
        socket->abort();
        socket->deleteLater();
        if (alive) done(data, error);
    };
    connect(socket, &QLocalSocket::connected, this, [=] {
        QJsonObject request{{QStringLiteral("method"), QString::fromLatin1(method)},
                            {QStringLiteral("path"), QStringLiteral("/api") + path}};
        if (!body.isEmpty()) request[QStringLiteral("body")] = QJsonDocument::fromJson(body).object();
        socket->write(QJsonDocument(request).toJson(QJsonDocument::Compact) + '\n');
    });
    connect(socket, &QLocalSocket::readyRead, this, [=, this] {
        answer->append(socket->readAll());
        if (!answer->contains('\n')) return;
        const QJsonObject reply = QJsonDocument::fromJson(answer->left(answer->indexOf('\n'))).object();
        const int status = reply.value(QStringLiteral("status")).toInt();
        const QJsonValue data = reply.value(QStringLiteral("body"));
        if (status == 0 || status >= 400) {
            const QString text = data.toObject().value(QStringLiteral("error")).toString();
            finish({}, text.isEmpty() ? QStringLiteral("HTTP %1").arg(status) : text);
            return;
        }
        finish(data.isArray() ? data : QJsonValue(data.toObject()), {});
    });
    connect(socket, &QLocalSocket::errorOccurred, this, [=, this] { finish({}, notRunning(socket->errorString())); });
    connect(socket, &QLocalSocket::disconnected, this,
            [=, this] { finish({}, notRunning(QStringLiteral("the service closed the connection"))); });
    connect(timer, &QTimer::timeout, this,
            [=, this] { finish({}, notRunning(QStringLiteral("no answer in %1 s").arg(timeoutMs / 1000))); });
    timer->start(timeoutMs);
    socket->connectToServer(m_socket);
}

void Client::send(const QByteArray &method, const QString &path, const QByteArray &body, QObject *context,
                  const Done &done, int timeoutMs) {
    // Vibe, Omo Agent, Wipe & recover and Virtual machines act as the user, so the window does them itself
    // (src/tools/); the service doesn't serve them
    {
        QPointer<QObject> alive(context);
        const QJsonDocument parsed = QJsonDocument::fromJson(body);
        const QJsonValue value = parsed.isObject() ? QJsonValue(parsed.object()) : QJsonValue(QJsonValue::Null);
        if (usertools::handle(QString::fromLatin1(method), path, value, [alive, done](const usertools::Reply &r) {
                if (!alive) return;
                if (r.status >= 400) {
                    const QString text = r.body.toObject().value(QStringLiteral("error")).toString();
                    done({}, text.isEmpty() ? QStringLiteral("HTTP %1").arg(r.status) : text);
                    return;
                }
                done(r.body, {});
            }))
            return;
    }
    sendSocket(method, path, body, context, done, timeoutMs);
}

void Client::call(QObject *owner, const QString &method, const QString &path, const QVariant &body,
                  const QJSValue &done) {
    auto finish = [this, done](const QJsonValue &data, const QString &error) mutable {
        if (!done.isCallable() || !m_engine) return;
        done.call({m_engine->toScriptValue(data.toVariant()), QJSValue(error)});
    };
    if (method == QLatin1String("POST"))
        post(path, QJsonObject::fromVariantMap(body.toMap()), owner, finish);
    else if (method == QLatin1String("DELETE"))
        send("DELETE", path, {}, owner, finish, 10000);
    else
        get(path, owner, finish);
}

bool Client::wipeRunning() const { return usertools::wipe::busy(); }
bool Client::vmRunning() const { return usertools::vms::busy(); }
bool Client::recoverRunning() const { return usertools::recover::busy(); }

void Client::openInBrowser(const QString &url) { QProcess::startDetached(QStringLiteral("xdg-open"), {url}); }
