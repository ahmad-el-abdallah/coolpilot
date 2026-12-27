#pragma once
// Running the programs the service asks questions of (systemctl, nvidia-smi, ...), found on the PATH.
#include <QString>
#include <QStringList>

#include <optional>

class QProcess;

namespace tools {

bool onPath(const QString &program);

struct Output {
    QString out, err;
    int exitCode = -1; // -1 when it did not exit by itself
};

// Starts `p`, already set up with its environment, folder and channels, and reads what it prints until it ends.
// None if it can't start or takes longer than the timeout (it is killed then).
std::optional<Output> runToEnd(QProcess &p, const QString &path, const QStringList &args, int timeoutMs);

// Runs `program` to the end and returns what it printed (standard output).
// None if the program isn't on the PATH, can't start, or takes longer than the timeout (it is killed then). The exit
// code is not looked at.
std::optional<QString> run(const QString &program, const QStringList &args, int timeoutMs);

// The exit code of a program (output thrown away); None if it isn't on the PATH, can't start or takes longer than the
// timeout
std::optional<int> status(const QString &program, const QStringList &args, int timeoutMs);

// Like run(), with standard output and standard error apart, and the exit code
std::optional<Output> runSeparate(const QString &program, const QStringList &args, int timeoutMs);

} // namespace tools
