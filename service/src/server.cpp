#include "server.h"

#include "api.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QTimer>
#include <cstdio>
#include <sys/socket.h>

namespace {

QByteArray line(int status, const QJsonValue &body) {
    return QJsonDocument(QJsonObject{{"status", status}, {"body", body}}).toJson(QJsonDocument::Compact) + '\n';
}

QByteArray refusal(int status, const QString &message) { return line(status, QJsonObject{{"error", message}}); }

// One connection: reads lines, answers each. A line over MaxLine is thrown away as it arrives and answered with 413.
class Connection : public QObject {
public:
    Connection(QLocalSocket *socket) : QObject(socket), socket_(socket) {
        // a connection that says nothing for this long is closed (the window just connects again)
        auto *idle = new QTimer(this);
        idle->setSingleShot(true);
        idle->setInterval(Server::IdleSeconds * 1000);
        connect(idle, &QTimer::timeout, socket, &QLocalSocket::abort);
        idle->start();
        connect(socket, &QLocalSocket::readyRead, idle, qOverload<>(&QTimer::start));
        connect(socket, &QLocalSocket::readyRead, this, &Connection::onData);
        connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
    }

private:
    void onData() {
        buffer_ += socket_->readAll();
        for (;;) {
            const int nl = buffer_.indexOf('\n');
            if (nl < 0) {
                if (buffer_.size() > Server::MaxLine) { tooLong_ = true; buffer_.clear(); }
                return;
            }
            const QByteArray text = buffer_.left(nl);
            buffer_.remove(0, nl + 1);
            if (tooLong_ || text.size() > Server::MaxLine) {
                tooLong_ = false;
                socket_->write(refusal(413, QStringLiteral("the request is too long")));
                continue;
            }
            socket_->write(answer(text));
        }
    }

    static QByteArray answer(const QByteArray &text) {
        QJsonParseError err;
        const QJsonDocument doc = QJsonDocument::fromJson(text, &err);
        if (err.error != QJsonParseError::NoError || !doc.isObject()) return refusal(400, QStringLiteral("each request must be one JSON object on a line"));
        const QJsonObject req = doc.object();
        const QString method = req["method"].toString(), path = req["path"].toString();
        if (method.isEmpty() || !path.startsWith(QLatin1Char('/'))) return refusal(400, QStringLiteral("a request needs a method and a path"));
        QJsonValue body = req["body"];
        if (req.contains(QStringLiteral("text"))) {  // a body that is text: valid JSON is used as it is, anything else counts as no body
            const QJsonDocument inner = QJsonDocument::fromJson(req["text"].toString().toUtf8());
            body = inner.isObject() ? QJsonValue(inner.object()) : inner.isArray() ? QJsonValue(inner.array()) : QJsonValue(QJsonValue::Null);
        }
        const Reply r = api::handle(method, path, body);
        return line(r.status, r.body);
    }

    QLocalSocket *socket_;
    QByteArray buffer_;
    bool tooLong_ = false;
};

}  // namespace

Server::Server(const QString &socketPath, uint allowedUser, QObject *parent) : QObject(parent), socketPath_(socketPath), allowedUser_(allowedUser) {
    // everybody may connect; who may *talk* is decided by the caller's user id below
    server_.setSocketOptions(QLocalServer::WorldAccessOption);
    server_.setListenBacklogSize(128);
    connect(&server_, &QLocalServer::newConnection, this, &Server::accept);
}

bool Server::listen(QString *why) {
    QDir().mkpath(QFileInfo(socketPath_).absolutePath());
    QLocalServer::removeServer(socketPath_);
    if (!server_.listen(socketPath_)) {
        *why = server_.errorString();
        return false;
    }
    return true;
}

void Server::accept() {
    while (QLocalSocket *s = server_.nextPendingConnection()) {
        ucred cred{};
        socklen_t len = sizeof cred;
        const bool known = ::getsockopt(static_cast<int>(s->socketDescriptor()), SOL_SOCKET, SO_PEERCRED, &cred, &len) == 0;
        if (!known || (cred.uid != 0 && cred.uid != allowedUser_)) {
            // answer the first line with 403 so the caller learns why; one that sends nothing is cut off after a few seconds
            QTimer::singleShot(Server::RefusedSeconds * 1000, s, &QLocalSocket::abort);
            connect(s, &QLocalSocket::readyRead, s, [s] {
                s->readAll();
                s->write(refusal(403, QStringLiteral("not allowed: this service only answers root and the user CoolPilot was installed for")));
                s->disconnectFromServer();
            });
            connect(s, &QLocalSocket::disconnected, s, &QObject::deleteLater);
            continue;
        }
        if (open_ >= MaxConnections) {
            s->write(refusal(503, QStringLiteral("too many connections")));
            s->disconnectFromServer();
            connect(s, &QLocalSocket::disconnected, s, &QObject::deleteLater);
            continue;
        }
        ++open_;
        connect(s, &QObject::destroyed, this, [this] { --open_; });
        new Connection(s);
    }
}
