#pragma once
// Running the programs the service asks questions of (journalctl, dmesg, ...), found on the PATH.
#include <QString>
#include <QStringList>
#include <optional>

namespace tools {

bool onPath(const QString &program);

// Runs `program` to the end and returns what it printed (standard output; with `withErrors` also standard error).
// None if the program isn't on the PATH, can't start, or takes longer than the timeout (it is killed then). The exit code is not looked at.
std::optional<QString> run(const QString &program, const QStringList &args, int timeoutMs, bool withErrors = false);

// The exit code of a program (output thrown away); None if it isn't on the PATH, can't start or takes longer than the timeout
std::optional<int> status(const QString &program, const QStringList &args, int timeoutMs);

struct Output {
    QString out, err;
    int code = -1;   // the exit code (-1 when it did not exit by itself)
};

// The same, with standard output and standard error apart, in a working folder and with `env` ("NAME=value") added to the service's own environment.
std::optional<Output> runSeparate(const QString &program, const QStringList &args, int timeoutMs, const QString &workDir = {}, const QStringList &env = {});

}  // namespace tools
