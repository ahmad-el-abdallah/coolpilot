#include "base/tools.h"

#include <QElapsedTimer>
#include <QProcess>
#include <QProcessEnvironment>
#include <QStandardPaths>

namespace tools {

bool onPath(const QString &program) { return !QStandardPaths::findExecutable(program).isEmpty(); }

std::optional<Output> runToEnd(QProcess &p, const QString &path, const QStringList &args, int timeoutMs) {
    p.setStandardInputFile(QProcess::nullDevice());
    p.start(path, args);
    if (!p.waitForStarted(timeoutMs)) return std::nullopt;
    // read while it runs: a program that fills the pipe would wait for us forever
    QByteArray out, err;
    QElapsedTimer clock;
    clock.start();
    while (p.state() != QProcess::NotRunning) {
        const int left = timeoutMs - static_cast<int>(clock.elapsed());
        if (left <= 0) {
            p.kill();
            p.waitForFinished(500);
            return std::nullopt;
        }
        p.waitForReadyRead(std::min(left, 100));
        out += p.readAllStandardOutput();
        err += p.readAllStandardError();
    }
    out += p.readAllStandardOutput();
    err += p.readAllStandardError();
    return Output{QString::fromUtf8(out), QString::fromUtf8(err),
                  p.exitStatus() == QProcess::NormalExit ? p.exitCode() : -1};
}

std::optional<QString> run(const QString &program, const QStringList &args, int timeoutMs, bool withErrors) {
    const QString path = QStandardPaths::findExecutable(program);
    if (path.isEmpty()) return std::nullopt;
    QProcess p;
    if (withErrors) p.setProcessChannelMode(QProcess::MergedChannels);
    const auto done = runToEnd(p, path, args, timeoutMs);
    return done ? std::optional<QString>(done->out) : std::nullopt;
}

std::optional<Output> runSeparate(const QString &program, const QStringList &args, int timeoutMs,
                                  const QString &workDir, const QStringList &env) {
    const QString path = QStandardPaths::findExecutable(program);
    if (path.isEmpty()) return std::nullopt;
    QProcess p;
    if (!workDir.isEmpty()) p.setWorkingDirectory(workDir);
    if (!env.isEmpty()) {
        QProcessEnvironment e = QProcessEnvironment::systemEnvironment();
        for (const QString &kv : env) e.insert(kv.section(QLatin1Char('='), 0, 0), kv.section(QLatin1Char('='), 1));
        p.setProcessEnvironment(e);
    }
    return runToEnd(p, path, args, timeoutMs);
}

std::optional<int> status(const QString &program, const QStringList &args, int timeoutMs) {
    const QString path = QStandardPaths::findExecutable(program);
    if (path.isEmpty()) return std::nullopt;
    QProcess p;
    p.setStandardInputFile(QProcess::nullDevice());
    p.setStandardOutputFile(QProcess::nullDevice());
    p.setStandardErrorFile(QProcess::nullDevice());
    p.start(path, args);
    if (!p.waitForFinished(timeoutMs)) {
        p.kill();
        p.waitForFinished(500);
        return std::nullopt;
    }
    return p.exitStatus() == QProcess::NormalExit ? std::optional<int>(p.exitCode()) : std::nullopt;
}

} // namespace tools
