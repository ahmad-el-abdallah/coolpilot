#include "instance.h"

#include <QLocalSocket>
#include <QProcess>

#include <unistd.h>

QString Instance::name() {
    const QString given = qEnvironmentVariable("COOLPILOT_WINDOW_INSTANCE");
    if (!given.isEmpty()) return given;
    // In the user's own runtime folder (mode 0700), so no other user can take the name first; without one, the name in
    // the temp folder
    const QString runtime = qEnvironmentVariable("XDG_RUNTIME_DIR");
    return runtime.isEmpty() ? QStringLiteral("coolpilot-window-%1").arg(getuid())
                             : runtime + QStringLiteral("/coolpilot-window");
}

bool Instance::tellRunning(const QString &page) {
    QLocalSocket socket;
    socket.connectToServer(name());
    if (!socket.waitForConnected(500)) return false;
    socket.write("show " + page.toUtf8() + "\n");
    socket.waitForBytesWritten(1000);
    // The other window closes its end once it has read; waiting for that keeps the line from being lost
    socket.waitForDisconnected(1000);
    return true;
}

bool Instance::listen() {
    QLocalServer::removeServer(name()); // a left-over name of a window that crashed
    m_server.setSocketOptions(QLocalServer::UserAccessOption);
    if (!m_server.listen(name())) return false;
    connect(&m_server, &QLocalServer::newConnection, this, [this] {
        while (QLocalSocket *socket = m_server.nextPendingConnection()) {
            connect(socket, &QLocalSocket::readyRead, this, [this, socket] {
                if (!socket->canReadLine()) return;
                const QString line = QString::fromUtf8(socket->readLine()).trimmed();
                socket->disconnectFromServer();
                if (line.startsWith(QLatin1String("show"))) emit shown(line.mid(4).trimmed());
            });
            connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
        }
    });
    return true;
}

namespace {
// True if the command ran, ended with 0, and printed no "error" (some Hyprland versions answer an unknown dispatcher
// with 0 and a message)
bool worked(const QString &program, const QStringList &arguments) {
    QProcess process;
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.start(program, arguments);
    if (!process.waitForFinished(5000)) {
        process.kill();
        process.waitForFinished(1000);
        return false;
    }
    return process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0 &&
           !process.readAll().toLower().contains("error");
}
} // namespace

void Instance::focus() {
    // The window class (app id) is "coolpilot"
    if (!qEnvironmentVariableIsEmpty("HYPRLAND_INSTANCE_SIGNATURE")) {
        // Lua-based Hyprland first, the older command if that fails
        if (!worked(QStringLiteral("hyprctl"),
                    {QStringLiteral("dispatch"), QStringLiteral("hl.dsp.focus({ window = \"class:^coolpilot$\" })")}))
            worked(QStringLiteral("hyprctl"),
                   {QStringLiteral("dispatch"), QStringLiteral("focuswindow"), QStringLiteral("class:^coolpilot$")});
    } else if (!qEnvironmentVariableIsEmpty("SWAYSOCK")) {
        worked(QStringLiteral("swaymsg"), {QStringLiteral("[app_id=\"^coolpilot$\"] focus")});
    }
}
