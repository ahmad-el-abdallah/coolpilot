#include "usertools.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTimer>
#include <QUrl>

#include <memory>
#include <unistd.h>

namespace usertools {

namespace {

QString findProgram(const QString &name, const QStringList &folders) {
    for (const QString &dir : folders) {
        const QFileInfo f(dir + QLatin1Char('/') + name);
        if (f.isFile() && f.isExecutable()) return f.absoluteFilePath();
    }
    return {};
}

const QStringList SYSTEM_FOLDERS{QStringLiteral("/usr/local/bin"), QStringLiteral("/usr/bin"), QStringLiteral("/bin")};

struct Known {
    QString stamp, text;
};

QHash<QString, Known> &answers() {
    static QHash<QString, Known> a;
    return a;
}

} // namespace

QString home() {
    const QString given = qEnvironmentVariable("COOLPILOT_VIBE_HOME");
    return given.isEmpty() ? QDir::homePath() : given;
}

QString which(const QString &name) {
    return findProgram(name, QStringList{home() + QStringLiteral("/.local/bin")} + SYSTEM_FOLDERS);
}
QString systemTool(const QString &name) { return findProgram(name, SYSTEM_FOLDERS); }

QString shellQuote(const QString &s) { // shlex.quote
    static const QRegularExpression safe(QStringLiteral("^[A-Za-z0-9@%+=:,./-]+$"));
    if (!s.isEmpty() && safe.match(s).hasMatch()) return s;
    QString q = s;
    q.replace(QLatin1Char('\''), QStringLiteral("'\"'\"'"));
    return QLatin1Char('\'') + q + QLatin1Char('\'');
}

QString realPath(const QString &path) {
    QString existing = path, rest;
    while (!QFileInfo::exists(existing) && !QFileInfo(existing).isSymLink() && existing.contains(QLatin1Char('/')) &&
           existing != QLatin1String("/")) {
        rest = existing.mid(existing.lastIndexOf(QLatin1Char('/'))) + rest;
        existing = existing.left(existing.lastIndexOf(QLatin1Char('/')));
        if (existing.isEmpty()) existing = QStringLiteral("/");
    }
    const QString resolved = QFileInfo(existing).canonicalFilePath();
    return (resolved.isEmpty() ? existing : resolved) + rest;
}

QProcessEnvironment toolEnvironment() {
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("PATH"), SYSTEM_FOLDERS.join(QLatin1Char(':')));
    return env;
}

bool hasSession() {
    return !qEnvironmentVariable("WAYLAND_DISPLAY").isEmpty() || !qEnvironmentVariable("DISPLAY").isEmpty();
}

bool launch(const QString &program, const QStringList &args, const std::function<void(int, bool)> &finished) {
    // Never deleted on purpose: a QProcess still running when it is deleted kills its program, and what we start (a
    // terminal, Vibe) must outlive the window.
    auto *p = new QProcess;
    p->setProgram(program);
    p->setArguments(args);
    p->setWorkingDirectory(QStringLiteral("/"));
    p->setStandardInputFile(QProcess::nullDevice());
    p->setStandardOutputFile(QProcess::nullDevice());
    p->setStandardErrorFile(QProcess::nullDevice());
    p->setChildProcessModifier([] { ::setsid(); });
    QObject::connect(p, &QProcess::finished, p, [p, finished](int code, QProcess::ExitStatus status) {
        if (finished) finished(code, status == QProcess::CrashExit);
        p->deleteLater();
    });
    p->start();
    if (!p->waitForStarted(5000)) {
        delete p;
        return false;
    }
    return true;
}

void openApp(const QString &name, const QString &program) {
    if (!hasSession()) throw Refusal{QStringLiteral("no logged-in desktop session")};
    if (!launch(program, {}))
        throw Refusal{QStringLiteral("could not start %1: %2 could not be started").arg(name, program)};
}

QStringList splitLines(const QString &text) {
    QStringList lines;
    QString current;
    for (int i = 0; i < text.size(); ++i) {
        const QChar c = text[i];
        if (c == QLatin1Char('\r') || c == QLatin1Char('\n') || c == QChar(0x0b) || c == QChar(0x0c) ||
            c == QChar(0x1c) || c == QChar(0x1d) || c == QChar(0x1e) || c == QChar(0x85) || c == QChar(0x2028) ||
            c == QChar(0x2029)) {
            if (c == QLatin1Char('\r') && i + 1 < text.size() && text[i + 1] == QLatin1Char('\n')) ++i;
            lines << current;
            current.clear();
        } else {
            current += c;
        }
    }
    if (!current.isEmpty()) lines << current;
    return lines;
}

QStringList readLines(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    return splitLines(QString::fromUtf8(f.readAll()));
}

QJsonArray lastLines(const QStringList &lines, int count) {
    return QJsonArray::fromStringList(lines.mid(qMax(0, int(lines.size()) - count)));
}

bool writeText(const QString &path, const QString &text) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) return false;
    f.write(text.toUtf8());
    return f.commit();
}

void answer(const QString &key, const QString &dependsOn, const QString &program, const QStringList &args,
            const std::function<void(const QString &)> &then) {
    const QFileInfo info(dependsOn);
    if (!info.exists()) {
        then({});
        return;
    }
    const QString stamp =
        QStringLiteral("%1/%2/%3").arg(dependsOn).arg(info.lastModified().toMSecsSinceEpoch()).arg(info.size());
    const auto known = answers().constFind(key);
    if (known != answers().constEnd() && known->stamp == stamp) {
        then(known->text);
        return;
    }
    auto *p = new QProcess(QCoreApplication::instance());
    p->setProcessEnvironment(toolEnvironment());
    p->setStandardInputFile(QProcess::nullDevice());
    p->setWorkingDirectory(QStringLiteral("/"));
    auto settled = std::make_shared<bool>(false);
    auto settle = [=](const QString &text) {
        if (*settled) return;
        *settled = true;
        answers().insert(key, {stamp, text});
        p->deleteLater();
        then(text);
    };
    QObject::connect(p, &QProcess::finished, p, [=](int code, QProcess::ExitStatus) {
        const QString out = QString::fromUtf8(p->readAllStandardOutput()).trimmed();
        settle(code == 0 ? out.section(QLatin1Char('\n'), 0, 0).left(80) : QString());
    });
    QObject::connect(p, &QProcess::errorOccurred, p, [=](QProcess::ProcessError) { settle({}); });
    auto *timer = new QTimer(p);
    timer->setSingleShot(true);
    QObject::connect(timer, &QTimer::timeout, p, [=] {
        p->kill();
        settle({});
    });
    timer->start(5000);
    p->start(program, args);
}

bool handle(const QString &method, const QString &pathAndQuery, const QJsonValue &body, const Done &done) {
    const QString path = pathAndQuery.section(QLatin1Char('?'), 0, 0);
    const QString query =
        pathAndQuery.contains(QLatin1Char('?')) ? pathAndQuery.section(QLatin1Char('?'), 1) : QString();
    QStringList seg = path.split(QLatin1Char('/')); // "", "vibe", ...
    for (QString &s : seg)
        if (s.contains(QLatin1Char('%'))) s = QUrl::fromPercentEncoding(s.toUtf8());
    if (seg.size() < 2) return false;
    if (seg[1] == QLatin1String("vibe")) return vibe::handle(method, seg, body, done);
    if (seg[1] == QLatin1String("omega-agent")) return omo::handle(method, seg, body, done);
    if (seg[1] == QLatin1String("wipe-files")) return wipe::handle(method, seg, query, body, done);
    if (seg[1] == QLatin1String("recover")) return recover::handle(method, seg, query, body, done);
    if (seg[1] == QLatin1String("vms")) return vms::handle(method, seg, body, done);
    return false;
}

} // namespace usertools
