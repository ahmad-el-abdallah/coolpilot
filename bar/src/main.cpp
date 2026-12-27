// coolpilot-bar: the one-line JSON for a status bar. Same output as `coolpilot bar` in
// backend/coolpilot/cli.py (bar_json and describe): keep the two in step until the Python one goes.
//
// Talks JSON lines to the running service on its Unix socket (COOLPILOT_SOCKET, default
// /run/coolpilot/socket), with POSIX sockets and no event loop, so a run takes a few milliseconds.
// Always prints one JSON line and exits 0, also when the service is down, because a bar shows
// whatever the command prints.
#include <QByteArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <QString>

#include "statustext.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

namespace {

constexpr int kTimeoutSeconds = 3;
constexpr qsizetype kAnswerLimit = 1 << 20;  // a status answer is about 500 bytes

struct Failure {
    QString message;
};

QByteArray socketPath() {
    const QByteArray path = qgetenv("COOLPILOT_SOCKET");
    return path.isEmpty() ? QByteArrayLiteral("/run/coolpilot/socket") : path;
}

QString notRunning(const QString &sock, const QString &why) {
    return QStringLiteral("CoolPilot isn't running (%1: %2)").arg(sock, why);
}

QJsonObject fetchStatus() {
    const QByteArray address = socketPath();
    const QString sock = QString::fromUtf8(address);

    sockaddr_un sa{};
    if (address.size() >= static_cast<qsizetype>(sizeof sa.sun_path))
        throw Failure{notRunning(sock, QStringLiteral("socket path too long"))};

    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        throw Failure{notRunning(sock, QString::fromLocal8Bit(std::strerror(errno)))};
    struct Closer { int fd; ~Closer() { ::close(fd); } } closer{fd};

    timeval timeout{kTimeoutSeconds, 0};
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout);
    ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof timeout);

    sa.sun_family = AF_UNIX;
    std::memcpy(sa.sun_path, address.constData(), static_cast<size_t>(address.size()));
    if (::connect(fd, reinterpret_cast<sockaddr *>(&sa), sizeof sa) != 0)
        throw Failure{notRunning(sock, QString::fromLocal8Bit(std::strerror(errno)))};

    static constexpr char kRequest[] = "{\"method\":\"GET\",\"path\":\"/api/status?crash=1\"}\n";
    constexpr qsizetype kRequestSize = static_cast<qsizetype>(sizeof(kRequest) - 1);
    for (qsizetype sent = 0; sent < kRequestSize;) {
        const ssize_t n = ::send(fd, kRequest + sent, static_cast<size_t>(kRequestSize - sent), MSG_NOSIGNAL);
        if (n < 0 && errno == EINTR)
            continue;
        if (n == 0)
            throw Failure{notRunning(sock, QStringLiteral("connection closed"))};
        if (n < 0)
            throw Failure{notRunning(sock, errno == EAGAIN || errno == EWOULDBLOCK
                                               ? QStringLiteral("timed out")
                                               : QString::fromLocal8Bit(std::strerror(errno)))};
        sent += n;
    }

    QByteArray raw;
    char buffer[8192];
    bool complete = false;
    while (raw.size() < kAnswerLimit) {
        const size_t want = static_cast<size_t>(std::min<qsizetype>(sizeof buffer, kAnswerLimit - raw.size()));
        const ssize_t n = ::recv(fd, buffer, want, 0);
        if (n == 0)
            break;
        if (n < 0) {
            if (errno == EINTR)
                continue;
            throw Failure{notRunning(sock, errno == EAGAIN || errno == EWOULDBLOCK
                                               ? QStringLiteral("timed out")
                                               : QString::fromLocal8Bit(std::strerror(errno)))};
        }
        raw.append(buffer, n);
        const qsizetype nl = raw.indexOf('\n');
        if (nl >= 0) {
            raw.truncate(nl);
            complete = true;
            break;
        }
    }

    if (!complete && raw.size() >= kAnswerLimit)
        throw Failure{QStringLiteral("answer too long")};
    if (raw.isEmpty())
        throw Failure{notRunning(sock, QStringLiteral("connection closed"))};

    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(raw, &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject())
        throw Failure{QStringLiteral("unreadable answer")};
    const QJsonObject answer = doc.object();
    const int code = answer.value(QStringLiteral("status")).toInt();
    const QJsonValue body = answer.value(QStringLiteral("body"));
    if (code != 200) {
        const QString text = body.toObject().value(QStringLiteral("error")).toString();
        throw Failure{text.isEmpty() ? QStringLiteral("HTTP %1").arg(code) : text};
    }
    if (!body.isObject())
        throw Failure{QStringLiteral("unreadable answer")};
    return body.toObject();
}

}  // namespace

int main() {
    QJsonObject out;
    try {
        const QJsonObject status = fetchStatus();
        out = statustext::barJson(&status, {});
    } catch (const Failure &f) {
        out = statustext::barJson(nullptr, f.message);
    }
    const QByteArray line = QJsonDocument(out).toJson(QJsonDocument::Compact) + '\n';
    std::fwrite(line.constData(), 1, static_cast<size_t>(line.size()), stdout);
    return 0;
}
