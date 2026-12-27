// coolpilot-cli: the `coolpilot` command. It asks the service on its Unix socket (no port), `export` indents by 4,
// and `open` starts coolpilot-window. Run as a program by tests/contract/test_cli_command.py.
#include "statustext.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QString>
#include <QStringList>
#include <QUrl>

#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

namespace {

struct CliError {
    QString message;
};

constexpr int TIMEOUT_SECONDS = 20;
constexpr qsizetype ANSWER_LIMIT = 64 * 1024 * 1024; // a backup or a status answer is far smaller

QString env(const char *name) { return QString::fromLocal8Bit(qgetenv(name)); }

void out(const QString &text) {
    const QByteArray bytes = text.toUtf8() + '\n'; // UTF-8 whatever the locale says (°, ·, —, ⚠, the bar icon)
    std::fwrite(bytes.constData(), 1, static_cast<size_t>(bytes.size()), stdout);
}

QString socketPath() {
    const QString p = env("COOLPILOT_SOCKET");
    return p.isEmpty() ? QStringLiteral("/run/coolpilot/socket") : p;
}

// Python's str() of a JSON value: None, True/False, a whole number without ".0"
QString pyStr(const QJsonValue &v) {
    if (v.isNull() || v.isUndefined()) return QStringLiteral("None");
    if (v.isBool()) return v.toBool() ? QStringLiteral("True") : QStringLiteral("False");
    if (v.isString()) return v.toString();
    if (v.isDouble()) {
        const double d = v.toDouble();
        return d == std::floor(d) && std::abs(d) < 1e15 ? QString::number(static_cast<qlonglong>(d))
                                                        : QString::number(d, 'g', 15);
    }
    return QString::fromUtf8(QJsonDocument(v.isArray() ? QJsonDocument(v.toArray()) : QJsonDocument(v.toObject()))
                                 .toJson(QJsonDocument::Compact));
}

// One request, one answer, on the service's socket. A failure status becomes the service's own words ("error"), else
// "HTTP <status>".
QJsonValue api(const QString &method, const QString &path, const QJsonValue &body = QJsonValue(QJsonValue::Undefined)) {
    const QString sock = socketPath();
    const QByteArray address = QFile::encodeName(sock);
    auto notRunning = [&](const QString &why) {
        return CliError{QStringLiteral("CoolPilot isn't running (%1: %2)").arg(sock, why)};
    };
    sockaddr_un sa{};
    if (address.size() >= static_cast<qsizetype>(sizeof sa.sun_path))
        throw notRunning(QStringLiteral("socket path too long"));
    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) throw notRunning(QString::fromLocal8Bit(std::strerror(errno)));
    struct Closer {
        int fd;
        ~Closer() { ::close(fd); }
    } closer{fd};
    timeval timeout{TIMEOUT_SECONDS, 0};
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout);
    ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof timeout);
    sa.sun_family = AF_UNIX;
    std::memcpy(sa.sun_path, address.constData(), static_cast<size_t>(address.size()));
    if (::connect(fd, reinterpret_cast<sockaddr *>(&sa), sizeof sa) != 0)
        throw notRunning(QString::fromLocal8Bit(std::strerror(errno)));

    QJsonObject request{{"method", method}, {"path", path}};
    if (!body.isUndefined()) request["body"] = body;
    const QByteArray line = QJsonDocument(request).toJson(QJsonDocument::Compact) + '\n';
    for (qsizetype sent = 0; sent < line.size();) {
        const ssize_t n = ::send(fd, line.constData() + sent, static_cast<size_t>(line.size() - sent), MSG_NOSIGNAL);
        if (n <= 0) throw notRunning(QString::fromLocal8Bit(std::strerror(errno)));
        sent += n;
    }
    QByteArray raw;
    char buffer[65536];
    while (!raw.endsWith('\n') && raw.size() < ANSWER_LIMIT) {
        const ssize_t n = ::recv(fd, buffer, sizeof buffer, 0);
        if (n == 0) break;
        if (n < 0)
            throw notRunning(errno == EAGAIN || errno == EWOULDBLOCK ? QStringLiteral("timed out")
                                                                     : QString::fromLocal8Bit(std::strerror(errno)));
        raw.append(buffer, n);
    }
    const QJsonObject answer = QJsonDocument::fromJson(raw).object();
    const int status = answer["status"].toInt();
    const QJsonValue result = answer["body"];
    if (status >= 400 || status == 0) {
        const QString text = result.toObject()["error"].toString();
        throw CliError{text.isEmpty() ? QStringLiteral("HTTP %1").arg(status) : text};
    }
    return result.isNull() || result.isUndefined() ? QJsonValue(QJsonObject()) : result;
}

QJsonValue get(const QString &path) { return api(QStringLiteral("GET"), path); }
QJsonValue post(const QString &path, const QJsonValue &body = QJsonValue(QJsonValue::Undefined)) {
    return api(QStringLiteral("POST"), path, body);
}

QStringList problems(const QJsonValue &results) {
    QStringList list;
    const QJsonObject o = results.toObject();
    for (auto it = o.begin(); it != o.end(); ++it) {
        const QString v = it.value().toString();
        if (v == QLatin1String("ok") || v.startsWith(QLatin1String("ok:")) || v.startsWith(QLatin1String("skipped")) ||
            v == QLatin1String("not supported"))
            continue;
        list << it.key() + QStringLiteral(": ") + v;
    }
    return list;
}

// Print, and show a desktop notification when run from a bar click (no terminal)
void notify(const QString &msg, const QStringList &trouble = {}) {
    const QString text =
        msg +
        (trouble.isEmpty() ? QString() : QStringLiteral(" (problems: %1)").arg(trouble.join(QStringLiteral("; "))));
    out(text);
    std::fflush(stdout);
    if (!::isatty(STDOUT_FILENO) && (!env("WAYLAND_DISPLAY").isEmpty() || !env("DISPLAY").isEmpty())) {
        QProcess p;
        p.setProgram(QStringLiteral("notify-send"));
        p.setArguments({QStringLiteral("-a"), QStringLiteral("CoolPilot"), QStringLiteral("CoolPilot"), text});
        p.setStandardOutputFile(QProcess::nullDevice());
        p.setStandardErrorFile(QProcess::nullDevice());
        p.startDetached();
    }
}

QString modeAlias(const QString &name) {
    static const QHash<QString, QString> aliases{{"silent", "quiet"},        {"quiet", "quiet"},
                                                 {"low-power", "low-power"}, {"balanced", "balanced"},
                                                 {"turbo", "performance"},   {"performance", "performance"}};
    return aliases.value(name, name);
}

bool allDigits(const QString &s) {
    if (s.isEmpty()) return false;
    for (const QChar c : s)
        if (c < QLatin1Char('0') || c > QLatin1Char('9')) return false;
    return true;
}

const char *HELP = "`coolpilot` command: control CoolPilot from a terminal, scripts or a status bar.\n"
                   "\n"
                   "Talks to the local CoolPilot service on its socket.\n"
                   "\n"
                   "    coolpilot                          open the CoolPilot window (same as: coolpilot open)\n"
                   "    coolpilot status [--json]          what the laptop is doing\n"
                   "    coolpilot bar                      one-line JSON for Omarchy's bar / Waybar\n"
                   "    coolpilot stability on|off|toggle\n"
                   "    coolpilot mode silent|balanced|turbo|next\n"
                   "    coolpilot fans default|stability|performance\n"
                   "    coolpilot profile [name]           list profiles, or apply one\n"
                   "    coolpilot gaming                   Gaming mode (best performance)\n"
                   "    coolpilot charge full|cancel|<20-100>\n"
                   "    coolpilot display extend|duplicate|internal|external\n"
                   "                                       what to show on which display, like Win+P\n"
                   "    coolpilot alerts [on|off|test]     desktop alerts (hot CPU, crashes, ...)\n"
                   "    coolpilot export [file]            save all settings to a file (default: print them)\n"
                   "    coolpilot import <file>            restore settings from an exported file\n"
                   "    coolpilot open                     open the CoolPilot window\n"
                   "    coolpilot help                     this list";

// Where the window program is: COOLPILOT_WINDOW_CMD (for tests), else next to this one, else on the PATH
QString windowProgram() {
    const QString given = env("COOLPILOT_WINDOW_CMD");
    if (!given.isEmpty()) return given;
    const QString beside = QCoreApplication::applicationDirPath() + QStringLiteral("/coolpilot-window");
    if (QFileInfo(beside).isExecutable()) return beside;
    return QStandardPaths::findExecutable(QStringLiteral("coolpilot-window"));
}

void printBarLine(const QStringList &) {
    QJsonObject line;
    try {
        const QJsonObject s = get(QStringLiteral("/api/status?crash=1")).toObject();
        line = statustext::barJson(&s, {});
    } catch (const CliError &e) {
        line = statustext::barJson(nullptr, e.message);
    }
    out(QString::fromUtf8(QJsonDocument(line).toJson(QJsonDocument::Compact)));
}

void printStatus(const QStringList &args) {
    const QJsonObject s = get(QStringLiteral("/api/status?crash=1")).toObject();
    if (args.contains(QStringLiteral("--json")))
        out(QString::fromUtf8(QJsonDocument(s).toJson(QJsonDocument::Indented)).trimmed());
    else
        out(statustext::describe(s).join(QLatin1Char('\n')));
}

void switchStability(const QStringList &args) {
    const QString want = args.value(0, QStringLiteral("toggle"));
    if (want != QLatin1String("on") && want != QLatin1String("off") && want != QLatin1String("toggle"))
        throw CliError{QStringLiteral("usage: coolpilot stability on|off|toggle")};
    const bool on = want == QLatin1String("toggle")
                        ? !get(QStringLiteral("/api/status")).toObject()["stability"].toBool()
                        : want == QLatin1String("on");
    const QJsonObject r = post(QStringLiteral("/api/stability"), QJsonObject{{"enabled", on}}).toObject();
    notify(QStringLiteral("Stability mode %1").arg(on ? QStringLiteral("on") : QStringLiteral("off")),
           problems(r["results"]));
}

// The performance mode that `coolpilot mode <wanted>` means on this laptop; empty when it has none
QString targetMode(const QString &wanted, const QString &current, const QStringList &choices) {
    QString target;
    if (wanted == QLatin1String("next")) {
        QStringList cycle;
        for (const QString &c : {QStringLiteral("quiet"), QStringLiteral("low-power"), QStringLiteral("balanced"),
                                 QStringLiteral("performance")})
            if (choices.contains(c)) cycle << c;
        const int at = cycle.indexOf(current);
        if (at >= 0)
            target = cycle[(at + 1) % cycle.size()];
        else if (!cycle.isEmpty())
            target = cycle[0];
    } else {
        target = modeAlias(wanted);
        if (target == QLatin1String("quiet") && !choices.contains(QStringLiteral("quiet")) &&
            choices.contains(QStringLiteral("low-power")))
            target = QStringLiteral("low-power");
    }
    return target;
}

void setMode(const QStringList &args) {
    if (args.isEmpty()) throw CliError{QStringLiteral("usage: coolpilot mode silent|balanced|turbo|next")};
    const QJsonObject s = get(QStringLiteral("/api/status")).toObject();
    QStringList choices;
    for (const QJsonValue &c : s["profiles"].toArray()) choices << c.toString();
    const QString target = targetMode(args[0], s["profile"].toString(), choices);
    if (target.isEmpty()) throw CliError{QStringLiteral("this laptop has no performance modes")};
    post(QStringLiteral("/api/settings/platform_profile"), QJsonObject{{"value", target}});
    notify(QStringLiteral("Performance mode: %1").arg(statustext::modeName(target)));
}

void setFans(const QStringList &args) {
    if (args.isEmpty() || (args[0] != QLatin1String("default") && args[0] != QLatin1String("stability") &&
                           args[0] != QLatin1String("performance")))
        throw CliError{QStringLiteral("usage: coolpilot fans default|stability|performance")};
    const QJsonObject r = post(QStringLiteral("/api/fans/mode"), QJsonObject{{"mode", args[0]}}).toObject();
    notify(QStringLiteral("Fans: %1").arg(args[0]), problems(r["results"]));
}

void listOrApplyProfile(const QStringList &args) {
    const QJsonArray profs = get(QStringLiteral("/api/profiles")).toObject()["profiles"].toArray();
    if (args.isEmpty()) {
        for (const QJsonValue &pv : profs) {
            const QJsonObject p = pv.toObject();
            out(QStringLiteral("%1 %2%3").arg(
                statustext::truthy(p["active"]) ? QStringLiteral("*") : QStringLiteral(" "), p["name"].toString(),
                statustext::truthy(p["boot"]) ? QStringLiteral("  (at boot)") : QString()));
        }
        return;
    }
    const QString name = args.join(QLatin1Char(' '));
    QString match;
    for (const QJsonValue &pv : profs)
        if (pv.toObject()["name"].toString().toLower() == name.toLower()) {
            match = pv.toObject()["name"].toString();
            break;
        }
    if (match.isEmpty()) throw CliError{QStringLiteral("no profile called '%1' (see: coolpilot profile)").arg(name)};
    const QString coded = QString::fromLatin1(
        QUrl::toPercentEncoding(match)); // "/", "?", "#" and "%" in a name must not mean anything in the path
    const QJsonObject r = post(QStringLiteral("/api/profiles/%1/apply").arg(coded)).toObject();
    notify(QStringLiteral("Profile applied: %1").arg(match), problems(r["results"]));
}

void setCharge(const QStringList &args) {
    const QString usage = QStringLiteral("usage: coolpilot charge full|cancel|<20-100>");
    if (args.isEmpty()) throw CliError{usage};
    if (args[0] == QLatin1String("full")) {
        const QJsonObject r = post(QStringLiteral("/api/battery/full-once"), QJsonObject{{"enabled", true}}).toObject();
        notify(QStringLiteral("Charging to 100% once — back to %1% when full").arg(pyStr(r["back_to"])));
    } else if (args[0] == QLatin1String("cancel")) {
        post(QStringLiteral("/api/battery/full-once"), QJsonObject{{"enabled", false}});
        notify(QStringLiteral("Charge-to-100% cancelled"));
    } else if (allDigits(args[0])) {
        bool ok = false;
        const qlonglong value = args[0].toLongLong(&ok);
        post(QStringLiteral("/api/settings/charge_limit"),
             QJsonObject{{"value", ok ? QJsonValue(value) : QJsonValue(1e19)}});
        notify(QStringLiteral("Charge limit: %1%")
                   .arg(QString(args[0]).remove(QRegularExpression(QStringLiteral("^0+(?=.)")))));
    } else {
        throw CliError{usage};
    }
}

void listOrArrangeDisplays(const QStringList &args) {
    const QHash<QString, QString> texts{{"extend", "Displays extended"},
                                        {"duplicate", "Displays duplicated"},
                                        {"internal", "Laptop screen only"},
                                        {"external", "External display only"}};
    if (args.isEmpty()) {
        for (const QJsonValue &mv : get(QStringLiteral("/api/monitors")).toObject()["monitors"].toArray()) {
            const QJsonObject m = mv.toObject();
            const QString state = statustext::truthy(m["disabled"]) ? QStringLiteral("off")
                                  : statustext::truthy(m["mirror_of"])
                                      ? QStringLiteral("same as %1").arg(pyStr(m["mirror_of"]))
                                      : pyStr(m["mode"]);
            out(QStringLiteral("%1 %2 · %3 · %4%5")
                    .arg(pyStr(m["number"]), pyStr(m["name"]), pyStr(m["label"]), state,
                         statustext::truthy(m["primary"]) ? QStringLiteral(" · main") : QString()));
        }
        return;
    }
    if (!texts.contains(args[0]))
        throw CliError{QStringLiteral("usage: coolpilot display [extend|duplicate|internal|external]")};
    const bool only = args[0] == QLatin1String("internal") || args[0] == QLatin1String("external");
    post(QStringLiteral("/api/monitors/project"),
         only ? QJsonObject{{"mode", "only"}, {"name", args[0]}} : QJsonObject{{"mode", args[0]}});
    notify(texts[args[0]]);
}

void showOrSetAlerts(const QStringList &args) {
    const QString want = args.value(0, QStringLiteral("status"));
    if (want == QLatin1String("on") || want == QLatin1String("off")) {
        post(QStringLiteral("/api/alerts"), QJsonObject{{"enabled", want == QLatin1String("on")}});
        notify(QStringLiteral("Desktop alerts %1").arg(want));
    } else if (want == QLatin1String("test")) {
        const QJsonObject r = post(QStringLiteral("/api/alerts/test")).toObject();
        if (!statustext::truthy(r["sent"]))
            throw CliError{QStringLiteral("test alert not shown: %1")
                               .arg(r.contains("error") ? pyStr(r["error"]) : QStringLiteral("unknown reason"))};
        QStringList via;
        for (const QJsonValue &v : r["via"].toArray()) via << v.toString();
        out(QStringLiteral("Test alert shown on %1 desktop(s) via %2")
                .arg(pyStr(r["sent"]), via.join(QStringLiteral(", "))));
    } else if (want == QLatin1String("status")) {
        const QJsonObject a = get(QStringLiteral("/api/alerts")).toObject();
        out(QStringLiteral("Desktop alerts: %1")
                .arg(statustext::truthy(a["enabled"]) ? QStringLiteral("on") : QStringLiteral("off")));
        for (const QJsonValue &iv : a["items"].toArray()) {
            const QJsonObject i = iv.toObject();
            const QString limit = i.contains("threshold")
                                      ? QStringLiteral(" (%1 %2)").arg(pyStr(i["threshold"]), pyStr(i["unit"]))
                                      : QString();
            out(QStringLiteral("  %1 %2%3")
                    .arg(statustext::truthy(i["enabled"]) ? QStringLiteral("✓") : QStringLiteral("·"),
                         pyStr(i["label"]), limit));
        }
    } else {
        throw CliError{QStringLiteral("usage: coolpilot alerts [on|off|test]")};
    }
}

void exportSettings(const QStringList &args) {
    const QJsonValue backup = get(QStringLiteral("/api/backup"));
    const QString data = QString::fromUtf8(QJsonDocument(backup.toObject()).toJson(QJsonDocument::Indented)).trimmed();
    if (!args.isEmpty()) {
        QFile f(args[0]);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
            throw CliError{QStringLiteral("[Errno %1] %2: '%3'")
                               .arg(errno)
                               .arg(QString::fromLocal8Bit(std::strerror(errno)), args[0])};
        const QByteArray bytes = (data + QLatin1Char('\n')).toUtf8();
        if (f.write(bytes) != bytes.size() || !f.flush())
            throw CliError{QStringLiteral("can't write %1: %2").arg(args[0], f.errorString())};
        out(QStringLiteral("Settings saved to %1").arg(args[0]));
    } else {
        out(data);
        if (std::fflush(stdout) != 0 || std::ferror(stdout))
            throw CliError{
                QStringLiteral("can't write the settings: %1").arg(QString::fromLocal8Bit(std::strerror(errno)))};
    }
}

void importSettings(const QStringList &args) {
    if (args.isEmpty()) throw CliError{QStringLiteral("usage: coolpilot import <file>")};
    QFile f(args[0]);
    if (!f.open(QIODevice::ReadOnly)) throw CliError{QStringLiteral("can't read %1: %2").arg(args[0], f.errorString())};
    QJsonParseError parse;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &parse);
    if (parse.error != QJsonParseError::NoError)
        throw CliError{QStringLiteral("can't read %1: %2").arg(args[0], parse.errorString())};
    const QJsonValue data = doc.isObject() ? QJsonValue(doc.object()) : QJsonValue(doc.array());
    const QJsonObject r = post(QStringLiteral("/api/backup/restore"), QJsonObject{{"data", data}}).toObject();
    for (const QJsonValue &w : r["warnings"].toArray()) out(QStringLiteral("  note: %1").arg(w.toString()));
    QStringList restored;
    for (const QJsonValue &v : r["restored"].toArray()) restored << v.toString();
    notify(QStringLiteral("Settings restored (%1)").arg(restored.join(QStringLiteral(", "))), problems(r["results"]));
}

void openWindow(const QStringList &args) {
    if (!args.isEmpty()) throw CliError{QStringLiteral("usage: coolpilot open")};
    if (env("WAYLAND_DISPLAY").isEmpty() && env("DISPLAY").isEmpty())
        throw CliError{QStringLiteral("no desktop here to open a window on (commands: coolpilot help)")};
    if (::geteuid() == 0 && !env("SUDO_USER").isEmpty())
        throw CliError{QStringLiteral("open it without sudo: coolpilot")};
    const QString program = windowProgram();
    if (program.isEmpty() || !QProcess::startDetached(program, {}))
        throw CliError{QStringLiteral("couldn't start the CoolPilot window (coolpilot-window)")};
}

using Command = void (*)(const QStringList &args); // throws CliError

const QHash<QString, Command> &commands() {
    static const QHash<QString, Command> c{
        {"bar", printBarLine},
        {"status", printStatus},
        {"stability", switchStability},
        {"mode", setMode},
        {"fans", setFans},
        {"gaming", [](const QStringList &) { listOrApplyProfile({QStringLiteral("Gaming")}); }},
        {"profile", listOrApplyProfile},
        {"charge", setCharge},
        {"display", listOrArrangeDisplays},
        {"alerts", showOrSetAlerts},
        {"export", exportSettings},
        {"import", importSettings},
        {"open", openWindow}};
    return c;
}

void run(QStringList args) {
    const QString what = args.isEmpty() ? QStringLiteral("open") : args.takeFirst();
    if (what == QLatin1String("-h") || what == QLatin1String("--help") || what == QLatin1String("help"))
        return out(QString::fromUtf8(HELP));
    const Command command = commands().value(what);
    if (!command) throw CliError{QStringLiteral("unknown command '%1' (see: coolpilot help)").arg(what)};
    command(args);
}

} // namespace

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QStringList args;
    for (int i = 1; i < argc; ++i) args << QString::fromUtf8(argv[i]); // UTF-8, not the locale's guess
    try {
        run(args);
        return 0;
    } catch (const CliError &e) {
        std::fflush(stdout);
        const QByteArray line = QStringLiteral("coolpilot: %1\n").arg(e.message).toUtf8();
        std::fwrite(line.constData(), 1, static_cast<size_t>(line.size()), stderr);
        return 1;
    }
}
