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

QJsonValue Response::json() const {
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(body, &err);
    if (err.error != QJsonParseError::NoError) return QJsonValue(QJsonValue::Undefined);
    return doc.isArray() ? QJsonValue(doc.array()) : doc.isObject() ? QJsonValue(doc.object()) : QJsonValue(QJsonValue::Undefined);
}

QString Response::reason() const {
    const QJsonValue j = json();
    if (j.isObject() && j.toObject().contains(QStringLiteral("message"))) return j.toObject()["message"].toString();
    return QString::fromUtf8(body).trimmed();
}

static QString statusWords(int status) {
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

QString Response::failure() const {
    if (status == 0) return error;
    return QStringLiteral("%1 %2 Error: %3 (\"%4\")").arg(status).arg(status >= 500 ? QStringLiteral("Server") : QStringLiteral("Client"), statusWords(status), reason());
}

QString socketPath() {
    const QString host = qEnvironmentVariable("DOCKER_HOST");
    if (host.startsWith(QLatin1String("unix://"))) return host.mid(7);
    return QStringLiteral("/var/run/docker.sock");
}

QString quote(const QString &s) { return QString::fromLatin1(QUrl::toPercentEncoding(s, "/:")); }

namespace {

// One call: connects, writes the request, reads until the answer is whole, then tells `done` once and goes away.
class Call : public QObject {
public:
    Call(const QString &method, const QString &path, const Query &query, const QByteArray &body, int idleMs, Done done, const Headers &headers)
        : QObject(QCoreApplication::instance()), done_(std::move(done)) {   // the app owns it: stopping the service frees it
        QByteArray target = path.toUtf8();
        for (int i = 0; i < query.size(); ++i)
            target += (i == 0 ? '?' : '&') + QUrl::toPercentEncoding(query[i].first) + '=' + QUrl::toPercentEncoding(query[i].second);
        request_ = method.toUtf8() + ' ' + target + " HTTP/1.1\r\nHost: docker\r\nUser-Agent: coolpilot\r\nConnection: close\r\nAccept: application/json\r\n";
        if (!body.isEmpty()) request_ += "Content-Type: application/json\r\n";
        for (const auto &header : headers) request_ += header.first + ": " + header.second + "\r\n";
        request_ += "Content-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body;
        timer_.setSingleShot(true);
        timer_.setInterval(idleMs);
        connect(&timer_, &QTimer::timeout, this, [this] { fail(QStringLiteral("the Docker Engine did not answer in time")); });
        connect(&socket_, &QLocalSocket::connected, this, [this] { socket_.write(request_); });
        connect(&socket_, &QLocalSocket::readyRead, this, [this] { timer_.start(); buffer_ += socket_.readAll(); parse(false); });
        connect(&socket_, &QLocalSocket::disconnected, this, [this] { buffer_ += socket_.readAll(); parse(true); });
        connect(&socket_, &QLocalSocket::errorOccurred, this, [this](QLocalSocket::LocalSocketError e) {
            if (e == QLocalSocket::PeerClosedError) return;
            fail(QStringLiteral("Cannot connect to the Docker daemon at unix://%1: %2").arg(socketPath(), socket_.errorString()));
        });
        timer_.start();
        socket_.connectToServer(socketPath());
    }

private:
    void fail(const QString &why) {
        Response r;
        r.error = why;
        finish(r);
    }

    void finish(const Response &r) {
        if (finished_) return;
        finished_ = true;
        timer_.stop();
        socket_.abort();
        Done d = std::move(done_);
        deleteLater();
        d(r);
    }

    // Look at what has arrived: the status line and headers, then the body by Content-Length, by chunks, or until the Engine closes.
    void parse(bool closed) {
        if (finished_) return;
        if (!headersDone_) {
            const int end = buffer_.indexOf("\r\n\r\n");
            if (end < 0) {
                if (closed) fail(QStringLiteral("the Docker Engine closed the connection without answering"));
                return;
            }
            const QList<QByteArray> lines = buffer_.left(end).split('\n');
            const QList<QByteArray> first = lines.value(0).trimmed().split(' ');
            status_ = first.value(1).toInt();
            for (int i = 1; i < lines.size(); ++i) {
                const QByteArray l = lines[i].trimmed();
                const int colon = l.indexOf(':');
                if (colon <= 0) continue;
                const QByteArray name = l.left(colon).trimmed().toLower(), value = l.mid(colon + 1).trimmed();
                if (name == "content-length") length_ = value.toLongLong();
                if (name == "transfer-encoding" && value.toLower().contains("chunked")) chunked_ = true;
            }
            buffer_.remove(0, end + 4);
            headersDone_ = true;
        }
        if (chunked_) {
            for (;;) {
                const int eol = buffer_.indexOf("\r\n");
                if (eol < 0) break;
                bool okNum = false;
                const qint64 size = buffer_.left(eol).split(';').value(0).trimmed().toLongLong(&okNum, 16);
                if (!okNum) return fail(QStringLiteral("the Docker Engine sent a broken answer"));
                if (size == 0) return complete();
                if (buffer_.size() < eol + 2 + size + 2) break;
                body_ += buffer_.mid(eol + 2, size);
                buffer_.remove(0, eol + 2 + size + 2);
            }
            if (closed) complete();
            return;
        }
        if (length_ >= 0) {
            if (buffer_.size() >= length_) {
                body_ = buffer_.left(length_);
                return complete();
            }
            if (closed) fail(QStringLiteral("the Docker Engine closed the connection in the middle of its answer"));
            return;
        }
        if (closed) {
            body_ = buffer_;
            complete();
        }
    }

    void complete() {
        Response r;
        r.status = status_;
        r.body = body_;
        finish(r);
    }

    Done done_;
    QLocalSocket socket_;
    QTimer timer_;
    QByteArray request_, buffer_, body_;
    int status_ = 0;
    qint64 length_ = -1;
    bool headersDone_ = false, chunked_ = false, finished_ = false;
};

}  // namespace

void request(const QString &method, const QString &path, const Query &query, const QByteArray &body, int idleMs, Done done, const Headers &headers) {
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
        get(gets[i].first, [st, i](const Response &r) {
            st->answers[i] = r;
            if (--st->left == 0) st->done(std::move(st->answers));
        }, gets[i].second);
}

}  // namespace engine
