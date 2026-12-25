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

// ---- the same words as describe() and bar_json() in cli.py ----

bool truthy(const QJsonValue &v) {
    switch (v.type()) {
    case QJsonValue::Bool: return v.toBool();
    case QJsonValue::Double: return v.toDouble() != 0;
    case QJsonValue::String: return !v.toString().isEmpty();
    case QJsonValue::Array: return !v.toArray().isEmpty();
    case QJsonValue::Object: return !v.toObject().isEmpty();
    default: return false;
    }
}

// Python's str(): a missing key is the dash we pass in, null prints "None", a number prints as itself.
QString shown(const QJsonObject &s, const QString &key, const QString &missing) {
    if (!s.contains(key))
        return missing;
    const QJsonValue v = s.value(key);
    if (v.isNull())
        return QStringLiteral("None");
    if (v.isString())
        return v.toString();
    if (v.isBool())
        return v.toBool() ? QStringLiteral("True") : QStringLiteral("False");
    const double d = v.toDouble();
    return d == std::floor(d) && std::abs(d) < 1e15 ? QString::number(static_cast<qlonglong>(d)) : QString::number(d, 'g', 15);
}

QString temp(const QJsonValue &v) {
    // round() half to even, like Python's
    return v.isDouble() ? QStringLiteral("%1°C").arg(static_cast<qlonglong>(std::nearbyint(v.toDouble()))) : QStringLiteral("—");
}

QString modeName(const QString &profile) {
    if (profile == QLatin1String("quiet") || profile == QLatin1String("low-power"))
        return QStringLiteral("Silent");
    if (profile == QLatin1String("balanced"))
        return QStringLiteral("Balanced");
    if (profile == QLatin1String("performance"))
        return QStringLiteral("Turbo");
    return profile.isEmpty() ? QStringLiteral("?") : profile;
}

QStringList describe(const QJsonObject &s) {
    const QString profile = s.value(QStringLiteral("profile")).toString();
    const QString gpu = s.value(QStringLiteral("gpu_state")).toString() == QLatin1String("suspended")
                            ? QStringLiteral("asleep") : temp(s.value(QStringLiteral("gpu_temp")));
    QStringList fans;
    for (const QJsonValue &f : s.value(QStringLiteral("fans")).toArray())
        if (!f.isNull())
            fans << shown(QJsonObject{{QStringLiteral("f"), f}}, QStringLiteral("f"), QString());
    const QString fanText = fans.isEmpty() ? QStringLiteral("—") : fans.join(QStringLiteral(" / "));
    const QString fanMode = s.contains(QStringLiteral("fan_mode")) ? shown(s, QStringLiteral("fan_mode"), {}) : QStringLiteral("default");
    const QString power = truthy(s.value(QStringLiteral("ac"))) ? QStringLiteral("on charger") : QStringLiteral("on battery");
    const double mhz = truthy(s.value(QStringLiteral("cpu_mhz"))) ? s.value(QStringLiteral("cpu_mhz")).toDouble() : 0;

    QStringList lines;
    lines << QStringLiteral("CoolPilot · %1").arg(s.value(QStringLiteral("device")).toString())
          << QStringLiteral("Stability mode: %1 · Performance mode: %2")
                 .arg(truthy(s.value(QStringLiteral("stability"))) ? QStringLiteral("ON") : QStringLiteral("off"), modeName(profile))
          << QStringLiteral("CPU %1 at %2 GHz · GPU %3").arg(temp(s.value(QStringLiteral("cpu_temp"))), QString::number(mhz / 1000, 'f', 2), gpu)
          << QStringLiteral("Fans %1 rpm (%2 fan mode)").arg(fanText, fanMode)
          << QStringLiteral("Battery %1% %2 · charge limit %3%%4")
                 .arg(shown(s, QStringLiteral("battery"), QStringLiteral("—")), power,
                      shown(s, QStringLiteral("charge_limit"), QStringLiteral("—")),
                      truthy(s.value(QStringLiteral("full_once"))) ? QStringLiteral(" · charging to 100% once") : QString());
    if (truthy(s.value(QStringLiteral("new_crash"))))
        lines << QStringLiteral("⚠ The laptop froze or restarted recently — open CoolPilot to see what happened");
    return lines;
}

QJsonObject barJson(const QJsonObject *s, const QString &error) {
    const QString icon = QStringLiteral("\U000F0210");  // nerd-font fan, in Omarchy's bar font
    if (!s)
        return {{QStringLiteral("text"), icon + QStringLiteral(" !")},
                {QStringLiteral("tooltip"), QStringLiteral("CoolPilot: %1").arg(error.isEmpty() ? QStringLiteral("not running") : error)},
                {QStringLiteral("class"), QStringLiteral("error")}};

    const bool crash = truthy(s->value(QStringLiteral("new_crash")));
    const bool stability = truthy(s->value(QStringLiteral("stability")));
    QString text = icon + QLatin1Char(' ') + temp(s->value(QStringLiteral("cpu_temp"))).remove(QLatin1Char('C'));
    if (crash)
        text = QStringLiteral("⚠ ") + text;
    QStringList tip = describe(*s);
    tip << QString() << QStringLiteral("Left-click: open · Right-click: Stability on/off · Middle-click: next mode");

    QJsonArray classes;
    if (stability)
        classes.append(QStringLiteral("active"));
    if (crash)
        classes.append(QStringLiteral("crash"));
    const QString profile = s->value(QStringLiteral("profile")).toString();
    return {{QStringLiteral("text"), text},
            {QStringLiteral("tooltip"), tip.join(QLatin1Char('\n'))},
            {QStringLiteral("class"), classes.isEmpty() ? QJsonValue(QStringLiteral("normal")) : QJsonValue(classes)},
            {QStringLiteral("alt"), stability ? QStringLiteral("stability") : profile}};
}

}  // namespace

int main() {
    QJsonObject out;
    const int portNumber = port();
    try {
        const QJsonObject status = fetchStatus(portNumber);
        out = barJson(&status, {});
    } catch (const Failure &f) {
        out = barJson(nullptr, f.message);
    }
    const QByteArray line = QJsonDocument(out).toJson(QJsonDocument::Compact) + '\n';
    std::fwrite(line.constData(), 1, static_cast<size_t>(line.size()), stdout);
    return 0;
}
