#include "terminalsetup.h"

#include "usertools.h"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>

namespace usertools {

void TerminalSetup::writeStatus(const QString &state) const { writeText(m_statusFile(), state + QLatin1Char('\n')); }

QString TerminalSetup::state() {
    const QString path = m_statusFile();
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return QStringLiteral("idle");
    const QString state = QString::fromUtf8(f.readAll()).trimmed();
    if (state == QLatin1String("running")) {
        // the terminal never started (none found, wrong display): the installer can't report anything, so don't leave
        // the page locked for hours
        if (m_launcher && m_launcher->finished && m_launcher->code != 0) {
            writeStatus(QStringLiteral("failed"));
            m_launcher.reset();
            return QStringLiteral("failed");
        }
        if (QFileInfo(path).lastModified().secsTo(QDateTime::currentDateTime()) > m_staleAfter)
            return QStringLiteral("idle");
        return state;
    }
    return state == QLatin1String("ok") || state == QLatin1String("failed") ? state : QStringLiteral("idle");
}

void TerminalSetup::start(const QString &command) {
    if (state() == QLatin1String("running")) throw Refusal{QStringLiteral("a setup is already running")};
    if (!hasSession()) throw Refusal{QStringLiteral("no logged-in desktop session to open a terminal in")};
    writeStatus(QStringLiteral("running"));
    // Always leaves ok or failed in the status file: pipefail makes a failed `curl | bash` count, and a trap makes
    // closing the terminal mid-run count too
    const QString shell =
        QStringLiteral(
            "trap 'echo failed > %1' HUP TERM; set -o pipefail; %2; rc=$?; "
            "[ \"$(cat %1 2>/dev/null)\" = running ] && { [ $rc -eq 0 ] && echo ok > %1 || echo failed > %1; }; "
            "echo; read -rp 'Press Enter to close. '")
            .arg(shellQuote(m_statusFile()), command);
    auto launcher = std::make_shared<Launcher>();
    m_launcher = launcher;
    if (!launch(QStringLiteral("xdg-terminal-exec"), {QStringLiteral("bash"), QStringLiteral("-lc"), shell},
                [launcher](int code, bool crashed) {
                    launcher->finished = true;
                    launcher->code = crashed ? 1 : code;
                })) {
        writeStatus(QStringLiteral("failed"));
        throw Refusal{QStringLiteral("could not open a terminal: xdg-terminal-exec could not be started")};
    }
}

} // namespace usertools
