#include "tools.h"

#include <QElapsedTimer>
#include <QProcess>
#include <QStandardPaths>

namespace tools {

std::optional<QString> run(const QString &program, const QStringList &args, int timeoutMs, bool withErrors) {
    const QString path = QStandardPaths::findExecutable(program);
    if (path.isEmpty()) return std::nullopt;
    QProcess p;
    if (!withErrors) p.setProcessChannelMode(QProcess::SeparateChannels);
    else p.setProcessChannelMode(QProcess::MergedChannels);
    p.setStandardInputFile(QProcess::nullDevice());
    p.start(path, args);
    if (!p.waitForStarted(timeoutMs)) return std::nullopt;
    QByteArray out;
    // read while it runs: a program that fills the pipe would wait for us forever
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
    }
    out += p.readAllStandardOutput();
    return QString::fromUtf8(out);
}

}  // namespace tools
