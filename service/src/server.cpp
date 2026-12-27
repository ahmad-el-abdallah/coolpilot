#include "server.h"

#include "api.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QPointer>
#include <QTimer>

#include <sys/socket.h>

namespace {

QByteArray line(int status, const QJsonValue &body) {
    return QJsonDocument(QJsonObject{{"status", status}, {"body", body}}).toJson(QJsonDocument::Compact) + '\n';
}

QByteArray refusal(int status, const QString &message) { return line(status, QJsonObject{{"error", message}}); }

// One connection: reads lines, answers each in order, one at a time (an answer may come later: Docker). A line over
// MAX_LINE is thrown away as it arrives and answered with 413.
class Connection : public QObject {
public:
    Connection(QLocalSocket *socket) : QObject(socket), m_socket(socket) {
        // a connection that says nothing for this long is closed (the window just connects again), unless it is waiting
        // for an answer
        m_idle = new QTimer(this);
        m_idle->setSingleShot(true);
        m_idle->setInterval(Server::IdleSeconds * 1000);
        connect(m_idle, &QTimer::timeout, this, [this] { m_busy ? m_idle->start() : m_socket->abort(); });
        m_idle->start();
        connect(socket, &QLocalSocket::readyRead, m_idle, qOverload<>(&QTimer::start));
        connect(socket, &QLocalSocket::readyRead, this, &Connection::onData);
        connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
    }

private:
    struct Item {
        QByteArray text;
        bool tooLong = false;
    };

    void onData() {
        m_buffer += m_socket->readAll();
        for (;;) {
            const int nl = m_buffer.indexOf('\n');
            if (nl < 0) {
                if (m_buffer.size() > Server::MAX_LINE) {
                    m_tooLong = true;
                    m_buffer.clear();
                }
                break;
            }
            const QByteArray text = m_buffer.left(nl);
            m_buffer.remove(0, nl + 1);
            m_queue.append({text, m_tooLong || text.size() > Server::MAX_LINE});
            m_tooLong = false;
        }
        pump();
    }

    // Answer the lines waiting, one at a time: the next starts when the one before has been answered
    void pump() {
        while (!m_busy && !m_queue.isEmpty()) {
            const Item item = m_queue.takeFirst();
            if (item.tooLong) {
                m_socket->write(refusal(413, QStringLiteral("the request is too long")));
                continue;
            }
            QJsonParseError err;
            const QJsonDocument doc = QJsonDocument::fromJson(item.text, &err);
            if (err.error != QJsonParseError::NoError || !doc.isObject()) {
                m_socket->write(refusal(400, QStringLiteral("each request must be one JSON object on a line")));
                continue;
            }
            const QJsonObject req = doc.object();
            const QString method = req["method"].toString(), path = req["path"].toString();
            if (method.isEmpty() || !path.startsWith(QLatin1Char('/'))) {
                m_socket->write(refusal(400, QStringLiteral("a request needs a method and a path")));
                continue;
            }
            QJsonValue body = req["body"];
            if (req.contains(QStringLiteral(
                    "text"))) { // a body that is text: valid JSON is used as it is, anything else counts as no body
                const QJsonDocument inner = QJsonDocument::fromJson(req["text"].toString().toUtf8());
                body = inner.isObject()  ? QJsonValue(inner.object())
                       : inner.isArray() ? QJsonValue(inner.array())
                                         : QJsonValue(QJsonValue::Null);
            }
            m_busy = true;
            m_inCall = true;
            QPointer<Connection> self(this);
            api::handleAsync(method, path, body, [self](const Reply &r) {
                if (!self) return; // the caller went away while it waited
                self->m_socket->write(line(r.status, r.body));
                self->m_busy = false;
                self->m_idle->start();
                if (!self->m_inCall) self->pump();
            });
            if (!self) return;
            m_inCall = false;
        }
    }

    QLocalSocket *m_socket;
    QTimer *m_idle = nullptr;
    QByteArray m_buffer;
    QList<Item> m_queue;
    bool m_tooLong = false, m_busy = false, m_inCall = false;
};

} // namespace

Server::Server(const QString &socketPath, uint allowedUser, QObject *parent)
    : QObject(parent), m_socketPath(socketPath), m_allowedUser(allowedUser) {
    // everybody may connect; who may *talk* is decided by the caller's user id below
    m_server.setSocketOptions(QLocalServer::WorldAccessOption);
    m_server.setListenBacklogSize(128);
    connect(&m_server, &QLocalServer::newConnection, this, &Server::accept);
}

bool Server::listen(QString *why) {
    QDir().mkpath(QFileInfo(m_socketPath).absolutePath());
    QLocalServer::removeServer(m_socketPath);
    if (!m_server.listen(m_socketPath)) {
        *why = m_server.errorString();
        return false;
    }
    return true;
}

void Server::accept() {
    while (QLocalSocket *s = m_server.nextPendingConnection()) {
        ucred cred{};
        socklen_t len = sizeof cred;
        const bool known =
            ::getsockopt(static_cast<int>(s->socketDescriptor()), SOL_SOCKET, SO_PEERCRED, &cred, &len) == 0;
        if (!known || (cred.uid != 0 && cred.uid != m_allowedUser)) {
            // answer the first line with 403 so the caller learns why; one that sends nothing is cut off after a few
            // seconds
            QTimer::singleShot(Server::RefusedSeconds * 1000, s, &QLocalSocket::abort);
            connect(s, &QLocalSocket::readyRead, s, [s] {
                s->readAll();
                s->write(refusal(
                    403, QStringLiteral(
                             "not allowed: this service only answers root and the user CoolPilot was installed for")));
                s->disconnectFromServer();
            });
            connect(s, &QLocalSocket::disconnected, s, &QObject::deleteLater);
            continue;
        }
        if (m_open >= MaxConnections) {
            s->write(refusal(503, QStringLiteral("too many connections")));
            s->disconnectFromServer();
            connect(s, &QLocalSocket::disconnected, s, &QObject::deleteLater);
            continue;
        }
        ++m_open;
        connect(s, &QObject::destroyed, this, [this] { --m_open; });
        new Connection(s);
    }
}
