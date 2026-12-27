// An installer that runs in a terminal, where its sudo prompt works. It reports through a status file: running, ok or
// failed.
#pragma once

#include <QString>
#include <memory>

namespace usertools {

class TerminalSetup {
public:
    // `statusFile` names the file (asked each time), `staleAfter` is the age in seconds at which a "running" status is
    // a leftover and not a live install
    TerminalSetup(QString (*statusFile)(), qint64 staleAfter) : m_statusFile(statusFile), m_staleAfter(staleAfter) {}

    // "idle", "running", "ok" or "failed"
    QString state();
    // Runs `command` (a bash command line) in a terminal; throws Refusal
    void start(const QString &command);

private:
    struct Launcher {
        bool finished = false;
        int code = 0;
    };

    void writeStatus(const QString &state) const;

    QString (*m_statusFile)();
    qint64 m_staleAfter;
    std::shared_ptr<Launcher> m_launcher; // the terminal's launcher, to notice one that failed to start
};

} // namespace usertools
