#include "records/crashdiag.h"

#include "base/failure.h"
#include "base/jsonutil.h"
#include "base/pyformat.h"
#include "base/timestamp.h"
#include "base/tools.h"
#include "records/blackbox.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QJsonValue>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QStandardPaths>

#include <csignal>
#include <unistd.h>

namespace crashdiag {

namespace {

const QRegularExpression
    CLEAN_END(QStringLiteral("Journal stopped|Stopped target|Unmounted|powering down|Reached target (System "
                             ")?(Shutdown|Power-Off|Reboot)|systemd-shutdown|Hibernat"),
              QRegularExpression::CaseInsensitiveOption);
const QRegularExpression
    BOOT_LINE(QStringLiteral("^\\s*(-?\\d+)\\s+([0-9a-f]{32})\\s+\\w{3},? (\\d{4}-\\d{2}-\\d{2} "
                             "\\d{2}:\\d{2}:\\d{2}).*?\\w{3},? (\\d{4}-\\d{2}-\\d{2} \\d{2}:\\d{2}:\\d{2})"));

QHash<QString, QString> g_bootCache; // how each finished boot ended: asked of the journal once

// journalctl --list-boots as objects {index, boot_id, first_entry, last_entry} (microseconds). JSON output needs
// systemd 251; older systemd only prints text.
QList<QJsonObject> listBoots() {
    if (const auto json = tools::run(QStringLiteral("journalctl"),
                                     {QStringLiteral("--list-boots"), QStringLiteral("-o"), QStringLiteral("json"),
                                      QStringLiteral("--no-pager")},
                                     15000)) {
        QJsonParseError err;
        const QJsonDocument doc = QJsonDocument::fromJson(json->toUtf8(), &err);
        if (err.error == QJsonParseError::NoError && doc.isArray()) {
            QList<QJsonObject> out;
            for (const QJsonValue &v : doc.array())
                if (v.isObject()) out.append(v.toObject());
            return out;
        }
    }
    const auto text =
        tools::run(QStringLiteral("journalctl"), {QStringLiteral("--list-boots"), QStringLiteral("--no-pager")}, 15000);
    if (!text) return {};
    QList<QJsonObject> out;
    for (const QString &line : text->split(QLatin1Char('\n'))) {
        const QRegularExpressionMatch m = BOOT_LINE.match(line);
        if (!m.hasMatch()) continue;
        const auto at = [](const QString &s) {
            return timestamp::local(QDate::fromString(s.left(10), QStringLiteral("yyyy-MM-dd")),
                                    QTime::fromString(s.mid(11), QStringLiteral("HH:mm:ss")));
        };
        out.append({{"index", m.captured(1).toInt()},
                    {"boot_id", m.captured(2)},
                    {"first_entry", at(m.captured(3)) * 1e6},
                    {"last_entry", at(m.captured(4)) * 1e6}});
    }
    return out;
}

const QStringList TESTS{"idle", "cpu", "ram", "gpu", "disk", "all"};
const QList<QPair<QString, QString>> AREAS{
    {"1", "top-left"},   {"2", "top-middle"}, {"3", "top-right"},   {"4", "palm-left"}, {"5", "touchpad"},
    {"6", "palm-right"}, {"7", "hinge-left"}, {"8", "hinge-right"}, {"9", "lift/tilt"}, {"0", "not-touching"}};
const QRegularExpression LOG_NAME(QStringLiteral("^[0-9]{8}-[0-9]{6}-[a-z]+(\\.kernel)?\\.log$"));

QString g_diagDir, g_user, g_home;
uint g_uid = 0;

QString script() { return g_diagDir + QStringLiteral("/crashdiag.sh"); }
QString logsDir() { return g_diagDir + QStringLiteral("/logs"); }

struct Run {
    QProcess *proc = nullptr;
    QString test;
    QJsonValue minutes, started;
    QStringList output; // the last 300 lines
    QByteArray partial;
};
Run g_run;

bool running() { return g_run.proc && g_run.proc->state() != QProcess::NotRunning; }

void takeOutput() {
    if (!g_run.proc) return;
    g_run.partial += g_run.proc->readAllStandardOutput();
    int nl;
    while ((nl = g_run.partial.indexOf('\n')) >= 0) {
        g_run.output << QString::fromUtf8(g_run.partial.left(nl));
        g_run.partial.remove(0, nl + 1);
        while (g_run.output.size() > 300) g_run.output.removeFirst();
    }
}

QStringList fileLines(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    QStringList lines = QString::fromUtf8(f.readAll()).split(QLatin1Char('\n'));
    if (!lines.isEmpty() && lines.last().isEmpty()) lines.removeLast();
    for (QString &l : lines)
        if (l.endsWith(QLatin1Char('\r'))) l.chop(1);
    return lines;
}

QString findIn(const QString &program, const QString &dirs) {
    for (const QString &d : dirs.split(QLatin1Char(':'))) {
        const QString p = d + QLatin1Char('/') + program;
        if (QFileInfo(p).isExecutable() && QFileInfo(p).isFile()) return p;
    }
    return {};
}

} // namespace

QJsonArray crashHistory(int limit) {
    if (!tools::onPath(QStringLiteral("journalctl"))) return blackbox::bootsFromSamples(limit);
    const QList<QJsonObject> boots = listBoots();
    QJsonArray out;
    for (int i = std::max(0, static_cast<int>(boots.size()) - limit); i < boots.size(); ++i) {
        const QJsonObject &b = boots[i];
        const QString id = b["boot_id"].toString();
        const double start = b["first_entry"].toDouble(0) / 1e6, end = b["last_entry"].toDouble(0) / 1e6;
        QString ending;
        if (b["index"].isDouble() && b["index"].toInt() == 0) {
            ending = QStringLiteral("running");
        } else if (g_bootCache.contains(id)) {
            ending = g_bootCache[id];
        } else {
            const auto t = tools::run(QStringLiteral("journalctl"),
                                      {QStringLiteral("-b"), id, QStringLiteral("-n"), QStringLiteral("80"),
                                       QStringLiteral("-o"), QStringLiteral("cat"), QStringLiteral("--no-pager")},
                                      15000);
            ending = !t                               ? QStringLiteral("unknown")
                     : CLEAN_END.match(*t).hasMatch() ? QStringLiteral("clean")
                                                      : QStringLiteral("crash");
            g_bootCache[id] = ending;
        }
        out.prepend(QJsonObject{{"index", json::orNull(b["index"])},
                                {"boot_id", json::orNull(b["boot_id"])},
                                {"start", start},
                                {"end", end},
                                {"ending", ending},
                                {"minutes", py::round((end - start) / 60, 1)}});
    }
    return out;
}

void configure(const QString &diagDir, const QString &user, uint uid, const QString &home) {
    g_diagDir = diagDir;
    g_user = user;
    g_uid = uid;
    g_home = home;
}

bool available() { return QFileInfo(script()).isFile(); }

QStringList testNames() { return TESTS; }

QJsonObject status() {
    takeOutput();
    QJsonArray out;
    const int from = std::max(0, static_cast<int>(g_run.output.size()) - 40);
    for (int i = from; i < g_run.output.size(); ++i) out.append(g_run.output[i]);
    QJsonObject areas;
    for (const auto &a : AREAS) areas[a.first] = a.second;
    QJsonArray tests;
    for (const QString &t : TESTS) tests.append(t);
    return {{"available", available()},
            {"running", running()},
            {"test", json::nullIfEmpty(g_run.test)},
            {"minutes", json::orNull(g_run.minutes)},
            {"started", json::orNull(g_run.started)},
            {"output", out},
            {"tests", tests},
            {"areas", areas}};
}

QJsonObject start(const QString &test, qint64 minutes) {
    if (!available()) throw Failure{QStringLiteral("%1 not found").arg(script())};
    if (!TESTS.contains(test)) throw Failure{QStringLiteral("unknown test '%1'").arg(test)};
    if (minutes < 1 || minutes > 120) throw Failure{QStringLiteral("minutes must be 1-120")};
    if (running()) throw Failure{QStringLiteral("a test is already running")};
    delete g_run.proc;
    g_run = Run();
    auto *p = new QProcess;
    p->setProcessChannelMode(QProcess::MergedChannels);
    p->setWorkingDirectory(g_diagDir);
    p->setChildProcessModifier(
        [] { ::setsid(); }); // its own session: Ctrl+C reaches the script and everything it started
    const QStringList vars{QStringLiteral("HOME=%1").arg(g_home), QStringLiteral("USER=%1").arg(g_user),
                           QStringLiteral("LOGNAME=%1").arg(g_user),
                           QStringLiteral("XDG_RUNTIME_DIR=/run/user/%1").arg(g_uid),
                           QStringLiteral("PATH=/usr/local/bin:/usr/bin:/bin")};
    const QString bash = findIn(QStringLiteral("bash"), QStringLiteral("/usr/local/bin:/usr/bin:/bin"));
    const QStringList args{script(), QStringLiteral("test"), test, QString::number(minutes)};
    if (::geteuid() == 0) {
        // as the desktop user, not root, so the logs belong to them
        p->start(QStandardPaths::findExecutable(QStringLiteral("runuser")),
                 QStringList{QStringLiteral("-u"), g_user, QStringLiteral("--"), QStringLiteral("env")} + vars +
                     QStringList{bash.isEmpty() ? QStringLiteral("bash") : bash} + args);
    } else {
        QProcessEnvironment e = QProcessEnvironment::systemEnvironment();
        for (const QString &kv : vars) e.insert(kv.section(QLatin1Char('='), 0, 0), kv.section(QLatin1Char('='), 1));
        p->setProcessEnvironment(e);
        p->start(bash.isEmpty() ? QStringLiteral("bash") : bash, args);
    }
    g_run.proc = p;
    if (!p->waitForStarted(5000)) throw Failure{QStringLiteral("could not start the test: %1").arg(p->errorString())};
    QObject::connect(p, &QProcess::readyReadStandardOutput, p, [] { takeOutput(); });
    g_run.test = test;
    g_run.minutes = static_cast<double>(minutes);
    g_run.started = timestamp::now();
    return status();
}

QJsonObject mark(const QString &area) {
    bool known = false;
    for (const auto &a : AREAS) known = known || a.first == area;
    if (!known) throw Failure{QStringLiteral("unknown area")};
    if (!running()) throw Failure{QStringLiteral("no test running")};
    g_run.proc->write(area.toUtf8());
    g_run.proc->waitForBytesWritten(1000);
    QString name;
    for (const auto &a : AREAS)
        if (a.first == area) name = a.second;
    return {{"ok", true}, {"area", name}};
}

QJsonObject stop() {
    if (!running()) return status();
    ::kill(-static_cast<pid_t>(g_run.proc->processId()),
           SIGINT); // the script's trap stops the load and logs "survived"
    if (!g_run.proc->waitForFinished(15000)) {
        ::kill(-static_cast<pid_t>(g_run.proc->processId()), SIGKILL);
        g_run.proc->waitForFinished(2000);
    }
    takeOutput();
    return status();
}

QJsonArray logs() {
    QJsonArray out;
    const QStringList names = QDir(logsDir()).entryList(QDir::Files, QDir::Name | QDir::Reversed);
    for (const QString &name : names) {
        if (!LOG_NAME.match(name).hasMatch() || name.contains(QLatin1String(".kernel"))) continue;
        const QStringList lines = fileLines(logsDir() + QLatin1Char('/') + name);
        int marks = 0;
        for (const QString &l : lines) marks += l.contains(QLatin1String("MARK")) ? 1 : 0;
        const bool many = lines.size() > 1;
        out.append(QJsonObject{{"name", name},
                               {"test", name.section(QLatin1Char('-'), 2).section(QLatin1Char('.'), 0, 0)},
                               {"lines", static_cast<int>(lines.size())},
                               {"marks", marks},
                               {"first", many ? QJsonValue(lines[1].left(10)) : QJsonValue(QJsonValue::Null)},
                               {"last", many ? QJsonValue(lines.last().left(10)) : QJsonValue(QJsonValue::Null)}});
    }
    return out;
}

QJsonObject readLog(const QString &name, int tail) {
    if (!LOG_NAME.match(name).hasMatch()) throw Failure{QStringLiteral("bad log name")};
    const QString path = logsDir() + QLatin1Char('/') + name;
    if (!QFileInfo(path).isFile()) throw Failure{QStringLiteral("no such log")};
    const QStringList lines = fileLines(path);
    QJsonArray header, body, kernel;
    if (!lines.isEmpty()) header.append(lines.first());
    for (int i = std::max(1, static_cast<int>(lines.size()) - tail); i < lines.size(); ++i) body.append(lines[i]);
    const QStringList k = fileLines(path.chopped(4) + QStringLiteral(".kernel.log"));
    for (int i = std::max(0, static_cast<int>(k.size()) - 50); i < k.size(); ++i) kernel.append(k[i]);
    return {{"name", name}, {"header", header}, {"lines", body}, {"kernel", kernel}};
}

QJsonArray results() {
    QJsonArray out;
    for (const QString &l : fileLines(g_diagDir + QStringLiteral("/results.txt"))) out.append(l);
    return out;
}

QString report() {
    if (!available()) throw Failure{QStringLiteral("%1 not found").arg(script())};
    // as root (it only reads): the kernel log sections need journal access, which a normal user doesn't have everywhere
    const auto r = tools::runSeparate(QStringLiteral("bash"), {script(), QStringLiteral("report")}, 30000, g_diagDir,
                                      {QStringLiteral("HOME=%1").arg(g_home)});
    if (!r) throw Failure{QStringLiteral("the report could not be made")};
    return r->out + r->err;
}

} // namespace crashdiag
