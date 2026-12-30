#include "vbox.h"

#include "usertools.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QTimer>

#include <memory>
#include <unistd.h>

namespace usertools::vms {
namespace {

// The first process whose name is `name` and whose command line holds `word`
qint64 findProcess(const QByteArray &name, const QByteArray &word) {
    for (const QString &entry : QDir(QStringLiteral("/proc")).entryList(QDir::Dirs)) {
        bool isPid = false;
        const qint64 pid = entry.toLongLong(&isPid);
        if (!isPid) continue;
        QFile comm(QStringLiteral("/proc/%1/comm").arg(pid));
        if (!comm.open(QIODevice::ReadOnly) || comm.readAll().trimmed() != name) continue;
        if (word.isEmpty()) return pid;
        QFile command(QStringLiteral("/proc/%1/cmdline").arg(pid));
        if (command.open(QIODevice::ReadOnly) && command.readAll().contains(word)) return pid;
    }
    return 0;
}

} // namespace

QString Result::error() const {
    static const QRegularExpression said(QStringLiteral("(?:^|\\n)VBoxManage(?:\\.exe)?: error: ([^\\n]+)"));
    const auto match = said.match(err.isEmpty() ? out : err);
    if (match.hasMatch()) return match.captured(1).trimmed();
    const QString text = err.trimmed();
    if (!text.isEmpty()) return text.section(QLatin1Char('\n'), -1).left(300);
    return code < 0 ? QStringLiteral("VirtualBox did not answer") : QStringLiteral("VirtualBox failed (%1)").arg(code);
}

QString program() {
    const QString given = qEnvironmentVariable("COOLPILOT_VBOXMANAGE");
    if (!given.isEmpty()) return QFileInfo(given).isExecutable() ? given : QString();
    return systemTool(QStringLiteral("VBoxManage"));
}

QString downloads() {
    const QString home = qEnvironmentVariable("COOLPILOT_VM_HOME");
    if (!home.isEmpty()) return home + QStringLiteral("/Downloads");
    return QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
}

void runProgram(const QString &program, const QStringList &args, const Then &then, int timeoutMs) {
    // When the window closes the commands under way end while there is still an event loop, and no answer starts
    // another one. The machines go on.
    static QSet<QProcess *> commands;
    static bool closing = false;
    static const bool watched = [] {
        QObject::connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, [] {
            closing = true;
            for (QProcess *p : std::as_const(commands)) {
                p->disconnect();
                p->kill();
                p->waitForFinished(1000);
            }
        });
        return true;
    }();
    Q_UNUSED(watched)
    if (closing) return;
    auto *p = new QProcess(QCoreApplication::instance());
    commands.insert(p);
    p->setProcessEnvironment(toolEnvironment());
    p->setStandardInputFile(QProcess::nullDevice());
    p->setWorkingDirectory(QStringLiteral("/"));
    // Its own session: the first call starts VirtualBox's service, and that runs the machines. A Ctrl+C in the terminal
    // CoolPilot was started from must not reach them.
    p->setChildProcessModifier([] { ::setsid(); });
    auto settled = std::make_shared<bool>(false);
    auto settle = [=](int code) {
        if (*settled) return;
        *settled = true;
        commands.remove(p);
        const Result r{code, QString::fromUtf8(p->readAllStandardOutput()),
                       QString::fromUtf8(p->readAllStandardError())};
        p->deleteLater();
        then(r);
    };
    QObject::connect(p, &QProcess::finished, p, [=](int code, QProcess::ExitStatus status) {
        settle(status == QProcess::NormalExit ? code : -1);
    });
    QObject::connect(p, &QProcess::errorOccurred, p, [=](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) settle(-1);
    });
    QTimer::singleShot(timeoutMs, p, [=] { p->kill(); });
    p->start(program, args);
}

void run(const QStringList &args, const Then &then, int timeoutMs) {
    const QString vbox = program();
    if (vbox.isEmpty()) {
        QTimer::singleShot(0, QCoreApplication::instance(),
                           [then] { then({-1, {}, QStringLiteral("VirtualBox isn't installed")}); });
        return;
    }
    // VirtualBox's service starts with the first command and is the parent of every machine. Some desktops (KDE) end
    // everything an app started when the app is closed, so the service gets a scope of its own and the machines stay.
    const QString scope = systemTool(QStringLiteral("systemd-run"));
    const bool own = qEnvironmentVariableIsEmpty("COOLPILOT_VBOXMANAGE") && !scope.isEmpty() &&
                     QFileInfo::exists(qEnvironmentVariable("XDG_RUNTIME_DIR") + QStringLiteral("/systemd/private")) &&
                     findProcess("VBoxSVC", {}) == 0;
    if (own)
        runProgram(scope,
                   QStringList{QStringLiteral("--user"), QStringLiteral("--scope"), QStringLiteral("--quiet"),
                               QStringLiteral("--collect"), QStringLiteral("--"), vbox} +
                       args,
                   then, timeoutMs);
    else
        runProgram(vbox, args, then, timeoutMs);
}

void runAll(QList<QStringList> commands, const std::function<void(const QString &)> &then) {
    if (commands.isEmpty()) {
        then({});
        return;
    }
    const QStringList first = commands.takeFirst();
    run(first, [commands, then](const Result &r) {
        if (r.ok())
            runAll(commands, then);
        else
            then(r.error());
    });
}

QHash<QString, QString> machineReadable(const QString &text) {
    QHash<QString, QString> values;
    for (const QString &line : text.split(QLatin1Char('\n'))) {
        QString key, value;
        if (line.startsWith(QLatin1Char('"'))) { // "SATA Controller-0-0"="/path"
            const qsizetype end = line.indexOf(QLatin1String("\"="));
            if (end < 0) continue;
            key = line.mid(1, end - 1);
            value = line.mid(end + 2);
        } else {
            const qsizetype end = line.indexOf(QLatin1Char('='));
            if (end < 0) continue;
            key = line.left(end);
            value = line.mid(end + 1);
        }
        value = value.trimmed();
        if (value.size() >= 2 && value.startsWith(QLatin1Char('"')) && value.endsWith(QLatin1Char('"')))
            value = value.mid(1, value.size() - 2);
        values.insert(key, value);
    }
    return values;
}

qint64 windowOf(const QString &uuid) { return findProcess("VirtualBoxVM", uuid.toLatin1()); }

} // namespace usertools::vms
