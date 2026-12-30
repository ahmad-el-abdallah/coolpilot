#include "helperprocess.h"

#include "usertools.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QProcess>
#include <QTimer>

#include <pwd.h>
#include <unistd.h>

namespace usertools {
namespace {
constexpr int REQUEST_TIMEOUT_MS = 20000;
}

HelperProcess::HelperProcess(const QString &program, const QString &called, const QString &folder, const char *override)
    : m_program(program), m_called(called), m_folder(folder), m_override(override) {}

QString HelperProcess::find() const {
    const QString given = qEnvironmentVariable(m_override);
    if (!given.isEmpty()) return QFileInfo(given).isExecutable() ? given : QString();
    const QString here = QCoreApplication::applicationDirPath();
    for (const QString &d : {QStringLiteral("/usr/local/libexec/coolpilot"), QStringLiteral("/usr/libexec/coolpilot"),
                             QStringLiteral("/opt/coolpilot/libexec"), here,
                             QDir::cleanPath(here + QStringLiteral("/../../%1/build").arg(m_folder))}) {
        const QFileInfo f(d + QLatin1Char('/') + m_program);
        if (f.isExecutable() && f.isFile()) return f.filePath();
    }
    return {};
}

bool HelperProcess::running() const { return m_process && m_process->state() != QProcess::NotRunning; }

QString HelperProcess::userName() {
    const passwd *pw = ::getpwuid(::getuid());
    return pw ? QString::fromLocal8Bit(pw->pw_name) : QString();
}
QString HelperProcess::userHome() {
    const passwd *pw = ::getpwuid(::getuid());
    if (!pw) throw Refusal{QStringLiteral("The desktop user can't be looked up")};
    return QString::fromLocal8Bit(pw->pw_dir);
}

QProcessEnvironment HelperProcess::plainEnvironment(const QString &home) {
    QProcessEnvironment env;
    env.insert(QStringLiteral("PATH"), QStringLiteral("/usr/local/bin:/usr/bin:/bin"));
    env.insert(QStringLiteral("HOME"), home);
    env.insert(QStringLiteral("LANG"), QStringLiteral("C.UTF-8"));
    env.insert(QStringLiteral("XDG_RUNTIME_DIR"),
               qEnvironmentVariable("XDG_RUNTIME_DIR", QStringLiteral("/run/user/%1").arg(::getuid())));
    return env;
}

void HelperProcess::start() {
    if (running()) return;
    const QString helper = find();
    if (helper.isEmpty()) throw Refusal{QStringLiteral("The %1 (%2) isn't installed").arg(m_called, m_program)};
    const QProcessEnvironment env = environment();
    auto *p = new QProcess(this);
    p->setProcessEnvironment(env);
    p->setWorkingDirectory(env.value(QStringLiteral("HOME")));
    p->setProcessChannelMode(QProcess::SeparateChannels);
    p->setStandardErrorFile(QProcess::nullDevice());
    p->setChildProcessModifier([] { ::setsid(); });
    connect(p, &QProcess::readyReadStandardOutput, this, [this, p] {
        if (p != m_process) return;
        m_buffer.append(p->readAllStandardOutput());
        qsizetype end;
        while ((end = m_buffer.indexOf('\n')) >= 0) {
            const QByteArray line = m_buffer.left(end);
            m_buffer.remove(0, end + 1);
            QJsonParseError parse;
            const QJsonDocument doc = QJsonDocument::fromJson(line, &parse);
            if (parse.error == QJsonParseError::NoError && doc.isObject()) event(doc.object());
        }
    });
    connect(p, &QProcess::finished, this, [this, p] {
        if (p == m_process) ended();
        p->deleteLater();
    });
    p->start(helper, {QStringLiteral("worker")});
    if (!p->waitForStarted(5000)) {
        const QString why = p->errorString();
        delete p;
        throw Refusal{QStringLiteral("The %1 can't start: %2").arg(m_called, why)};
    }
    m_process = p;
    m_buffer.clear();
    started();
}

void HelperProcess::send(const QJsonObject &command) {
    start();
    if (m_process->write(QJsonDocument(command).toJson(QJsonDocument::Compact) + '\n') < 0)
        throw Refusal{QStringLiteral("The %1 stopped answering").arg(m_called)};
}

void HelperProcess::ask(QJsonObject command, const Answer &then) {
    try {
        start();
    } catch (const Refusal &e) {
        return then({}, e.message);
    }
    const int req = ++m_lastRequest;
    auto *timer = new QTimer(this);
    timer->setSingleShot(true);
    m_waiting.insert(req, {then, timer});
    connect(timer, &QTimer::timeout, this,
            [this, req] { answer(req, {}, QStringLiteral("The %1 took too long to answer").arg(m_called)); });
    timer->start(REQUEST_TIMEOUT_MS);
    command[QStringLiteral("req")] = req;
    try {
        send(command);
    } catch (const Refusal &e) {
        answer(req, {}, e.message);
    }
}

bool HelperProcess::answer(int req, const QJsonObject &reply, const QString &error) {
    const Waiter w = m_waiting.take(req);
    if (!w.timer) return false;
    w.timer->deleteLater();
    w.then(reply, error);
    return true;
}

// The helper stopped (or was stopped): what was waiting for it gets an answer
void HelperProcess::ended() {
    m_process = nullptr;
    stopped();
    const auto waiting = m_waiting.keys();
    for (const int req : waiting) answer(req, {}, QStringLiteral("The %1 stopped answering").arg(m_called));
}

void HelperProcess::shutdown() {
    if (!running()) return;
    m_process->closeWriteChannel();
    if (!m_process->waitForFinished(30000)) m_process->terminate();
}

} // namespace usertools
