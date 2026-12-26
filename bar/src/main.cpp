// coolpilot-bar: the one-line JSON for a status bar. Same output as `coolpilot bar` in
// backend/coolpilot/cli.py (bar_json and describe): keep the two in step until the Python one goes.
//
// Talks plain HTTP/1.0 to the running service on 127.0.0.1, with POSIX sockets and no event loop,
// so a run takes a few milliseconds. Always prints one JSON line and exits 0, also when the
// service is down, because a bar shows whatever the command prints.
#include <QByteArray>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QRegularExpression>
#include <QString>
#include <QStringList>

#include "statustext.h"

#include <arpa/inet.h>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

namespace {

constexpr int kTimeoutSeconds = 3;
constexpr qsizetype kPageLimit = 65536;      // the token is near the top of the page
constexpr qsizetype kAnswerLimit = 1 << 20;  // a status answer is about 500 bytes

struct Failure {
    QString message;
};

int port() {
    const QByteArray text = qgetenv("COOLPILOT_PORT");
    bool ok = false;
    const int value = text.toInt(&ok);
    return ok && value > 0 && value < 65536 ? value : 8787;
}

// One request, one answer. Returns the status code and fills `body`.
int get(int portNumber, const QByteArray &path, const QByteArray &token, QByteArray &body) {
    const int fd = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        throw Failure{QString::fromLocal8Bit(std::strerror(errno))};
    struct Closer { int fd; ~Closer() { ::close(fd); } } closer{fd};

    timeval timeout{kTimeoutSeconds, 0};
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout);
    ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof timeout);

    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(static_cast<uint16_t>(portNumber));
    ::inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);
    if (::connect(fd, reinterpret_cast<sockaddr *>(&address), sizeof address) != 0)
        throw Failure{QString::fromLocal8Bit(std::strerror(errno))};

    // The service rejects any Host that is not 127.0.0.1:<port> or localhost:<port>.
    QByteArray request = "GET " + path + " HTTP/1.0\r\nHost: 127.0.0.1:" + QByteArray::number(portNumber)
                         + "\r\nConnection: close\r\n";
    if (!token.isEmpty())
        request += "X-CoolPilot-Token: " + token + "\r\n";
    request += "\r\n";
    for (qsizetype sent = 0; sent < request.size();) {
        const ssize_t n = ::send(fd, request.constData() + sent, static_cast<size_t>(request.size() - sent), MSG_NOSIGNAL);
        if (n <= 0)
            throw Failure{QString::fromLocal8Bit(std::strerror(errno))};
        sent += n;
    }

    const qsizetype limit = token.isEmpty() ? kPageLimit : kAnswerLimit;
    QByteArray raw;
    char buffer[8192];
    while (raw.size() < limit) {
        const ssize_t n = ::recv(fd, buffer, sizeof buffer, 0);
        if (n == 0)
            break;
        if (n < 0)
            throw Failure{errno == EAGAIN || errno == EWOULDBLOCK ? QStringLiteral("timed out")
                                                                  : QString::fromLocal8Bit(std::strerror(errno))};
        raw.append(buffer, n);
    }

    const qsizetype split = raw.indexOf("\r\n\r\n");
    if (split < 0 || !raw.startsWith("HTTP/"))
        throw Failure{QStringLiteral("not an answer from CoolPilot")};
    const QList<QByteArray> statusLine = raw.left(raw.indexOf("\r\n")).split(' ');
    body = raw.mid(split + 4);
    return statusLine.size() > 1 ? statusLine.at(1).toInt() : 0;
}

QString notRunning(int portNumber, const QString &why) {
    return QStringLiteral("CoolPilot isn't running on http://127.0.0.1:%1 (%2)").arg(portNumber).arg(why);
}

QJsonObject fetchStatus(int portNumber) {
    QByteArray page;
    int code = 0;
    try {
        code = get(portNumber, "/", {}, page);
    } catch (const Failure &f) {
        throw Failure{notRunning(portNumber, f.message)};
    }
    static const QRegularExpression pattern(QStringLiteral("name=\"coolpilot-token\" content=\"([^\"]+)\""));
    const auto match = pattern.match(QString::fromUtf8(page));
    if (code != 200 || !match.hasMatch())
        throw Failure{QStringLiteral("couldn't read the CoolPilot token from the page")};

    QByteArray body;
    try {
        code = get(portNumber, "/api/status?crash=1", match.captured(1).toUtf8(), body);
    } catch (const Failure &f) {
        throw Failure{notRunning(portNumber, f.message)};
    }
    const QJsonDocument doc = QJsonDocument::fromJson(body);
    if (code != 200) {
        const QString text = doc.object().value(QStringLiteral("error")).toString();
        throw Failure{text.isEmpty() ? QStringLiteral("HTTP %1").arg(code) : text};
    }
    if (!doc.isObject())
        throw Failure{QStringLiteral("unreadable answer")};
    return doc.object();
}

}  // namespace

int main() {
    QJsonObject out;
    const int portNumber = port();
    try {
        const QJsonObject status = fetchStatus(portNumber);
        out = statustext::barJson(&status, {});
    } catch (const Failure &f) {
        out = statustext::barJson(nullptr, f.message);
    }
    const QByteArray line = QJsonDocument(out).toJson(QJsonDocument::Compact) + '\n';
    std::fwrite(line.constData(), 1, static_cast<size_t>(line.size()), stdout);
    return 0;
}
