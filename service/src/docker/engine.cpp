#include "docker/engine.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QTimer>
#include <QUrl>

#include <memory>

namespace engine {

namespace {

QString statusWords(int status) {
    switch (status) {
    case 400: return QStringLiteral("Bad Request");
    case 401: return QStringLiteral("Unauthorized");
    case 403: return QStringLiteral("Forbidden");
    case 404: return QStringLiteral("Not Found");
    case 409: return QStringLiteral("Conflict");
    case 500: return QStringLiteral("Internal Server Error");
    case 501: return QStringLiteral("Not Implemented");
    case 503: return QStringLiteral("Service Unavailable");
    default: return QString();
    }
}

// One call: connects, writes the request, reads until the answer is whole, then tells `done` once and goes away.
class Call : public QObject {
public:
    Call(const QString &method, const QString &path, const Query &query, const QByteArray &body, int idleMs, Done done,
         const Headers &headers)
        : QObject(QCoreApplication::instance()),
          m_done(std::move(done)) { // the app owns it: stopping the service frees it
        QByteArray target = path.toUtf8();
        for (int i = 0; i < query.size(); ++i)
            target += (i == 0 ? '?' : '&') + QUrl::toPercentEncoding(query[i].first) + '=' +
                      QUrl::toPercentEncoding(query[i].second);
        m_request =
            method.toUtf8() + ' ' + target +
            " HTTP/1.1\r\nHost: docker\r\nUser-Agent: coolpilot\r\nConnection: close\r\nAccept: application/json\r\n";
        if (!body.isEmpty()) m_request += "Content-Type: application/json\r\n";
        for (const auto &header : headers) m_request += header.first + ": " + header.second + "\r\n";
        m_request += "Content-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body;
        m_timer.setSingleShot(true);
        m_timer.setInterval(idleMs);
        connect(&m_timer, &QTimer::timeout, this,
                [this] { fail(QStringLiteral("the Docker Engine did not answer in time")); });
        connect(&m_socket, &QLocalSocket::connected, this, [this] { m_socket.write(m_request); });
        connect(&m_socket, &QLocalSocket::readyRead, this, [this] {
            m_timer.start();
            m_buffer += m_socket.readAll();
            parse(false);
        });
        connect(&m_socket, &QLocalSocket::disconnected, this, [this] {
            m_buffer += m_socket.readAll();
            parse(true);
        });
        connect(&m_socket, &QLocalSocket::errorOccurred, this, [this](QLocalSocket::LocalSocketError e) {
            if (e == QLocalSocket::PeerClosedError) return;
            fail(QStringLiteral("Cannot connect to the Docker daemon at unix://%1: %2")
                     .arg(socketPath(), m_socket.errorString()));
        });
        m_timer.start();
        m_socket.connectToServer(socketPath());
    }

private:
    void fail(const QString &why) {
        Response r;
        r.error = why;
        finish(r);
    }

    void finish(const Response &r) {
        if (m_finished) return;
        m_finished = true;
        m_timer.stop();
        m_socket.abort();
        Done d = std::move(m_done);
        deleteLater();
        d(r);
    }

    // Look at what has arrived: the status line and headers, then the body by Content-Length, by chunks, or until the
    // Engine closes.
    void parse(bool closed) {
        if (m_finished) return;
        if (!m_headersDone) {
            const int end = m_buffer.indexOf("\r\n\r\n");
            if (end < 0) {
                if (closed) fail(QStringLiteral("the Docker Engine closed the connection without answering"));
                return;
            }
            const QList<QByteArray> lines = m_buffer.left(end).split('\n');
            const QList<QByteArray> first = lines.value(0).trimmed().split(' ');
            m_status = first.value(1).toInt();
            for (int i = 1; i < lines.size(); ++i) {
                const QByteArray l = lines[i].trimmed();
                const int colon = l.indexOf(':');
                if (colon <= 0) continue;
                const QByteArray name = l.left(colon).trimmed().toLower(), value = l.mid(colon + 1).trimmed();
                if (name == "content-length") m_length = value.toLongLong();
                if (name == "transfer-encoding" && value.toLower().contains("chunked")) m_chunked = true;
            }
            m_buffer.remove(0, end + 4);
            m_headersDone = true;
        }
        if (m_chunked) {
            for (;;) {
                const int eol = m_buffer.indexOf("\r\n");
                if (eol < 0) break;
                bool okNum = false;
                const qint64 size = m_buffer.left(eol).split(';').value(0).trimmed().toLongLong(&okNum, 16);
                if (!okNum) return fail(QStringLiteral("the Docker Engine sent a broken answer"));
                if (size == 0) return complete();
                if (m_buffer.size() < eol + 2 + size + 2) break;
                m_body += m_buffer.mid(eol + 2, size);
                m_buffer.remove(0, eol + 2 + size + 2);
            }
            if (closed) complete();
            return;
        }
        if (m_length >= 0) {
            if (m_buffer.size() >= m_length) {
                m_body = m_buffer.left(m_length);
                return complete();
            }
            if (closed) fail(QStringLiteral("the Docker Engine closed the connection in the middle of its answer"));
            return;
        }
        if (closed) {
            m_body = m_buffer;
            complete();
        }
    }

    void complete() {
        Response r;
        r.status = m_status;
        r.body = m_body;
        finish(r);
    }

    Done m_done;
    QLocalSocket m_socket;
    QTimer m_timer;
    QByteArray m_request, m_buffer, m_body;
    int m_status = 0;
    qint64 m_length = -1;
    bool m_headersDone = false, m_chunked = false, m_finished = false;
};

} // namespace

QJsonValue Response::json() const {
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(body, &err);
    if (err.error != QJsonParseError::NoError) return QJsonValue(QJsonValue::Undefined);
    return doc.isArray()    ? QJsonValue(doc.array())
           : doc.isObject() ? QJsonValue(doc.object())
                            : QJsonValue(QJsonValue::Undefined);
}

QString Response::reason() const {
    const QJsonValue j = json();
    if (j.isObject() && j.toObject().contains(QStringLiteral("message"))) return j.toObject()["message"].toString();
    return QString::fromUtf8(body).trimmed();
}

QString Response::failure() const {
    if (status == 0) return error;
    return QStringLiteral("%1 %2 Error: %3 (\"%4\")")
        .arg(status)
        .arg(status >= 500 ? QStringLiteral("Server") : QStringLiteral("Client"), statusWords(status), reason());
}

QString socketPath() {
    const QString host = qEnvironmentVariable("DOCKER_HOST");
    if (host.startsWith(QLatin1String("unix://"))) return host.mid(7);
    return QStringLiteral("/var/run/docker.sock");
}

QString quote(const QString &s) { return QString::fromLatin1(QUrl::toPercentEncoding(s, "/:")); }

void request(const QString &method, const QString &path, const Query &query, const QByteArray &body, int idleMs,
             Done done, const Headers &headers) {
    new Call(method, path, query, body, idleMs, std::move(done), headers);
}

void all(const std::vector<std::pair<QString, Query>> &gets, std::function<void(std::vector<Response>)> done) {
    struct State {
        std::vector<Response> answers;
        size_t left;
        std::function<void(std::vector<Response>)> done;
    };
    if (gets.empty()) {
        QTimer::singleShot(0, [done] { done({}); });
        return;
    }
    auto st = std::make_shared<State>();
    st->answers.resize(gets.size());
    st->left = gets.size();
    st->done = std::move(done);
    for (size_t i = 0; i < gets.size(); ++i)
        get(
            gets[i].first,
            [st, i](const Response &r) {
                st->answers[i] = r;
                if (--st->left == 0) st->done(std::move(st->answers));
            },
            gets[i].second);
}

} // namespace engine
