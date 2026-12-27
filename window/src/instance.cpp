#include "instance.h"

#include <QLocalSocket>
#include <QProcess>
#include <unistd.h>

QString Instance::name() {
    const QString given = qEnvironmentVariable("COOLPILOT_WINDOW_INSTANCE");
    return given.isEmpty() ? QStringLiteral("coolpilot-window-%1").arg(getuid()) : given;
}

bool Instance::tellRunning(const QString &page) {
    QLocalSocket socket;
    socket.connectToServer(name());
    if (!socket.waitForConnected(500))
        return false;
    socket.write("show " + page.toUtf8() + "\n");
    socket.waitForBytesWritten(1000);
    // The other window closes its end once it has read; waiting for that keeps the line from being lost
    socket.waitForDisconnected(1000);
    return true;
}

bool Instance::listen() {
    QLocalServer::removeServer(name());   // a left-over name of a window that crashed
    m_server.setSocketOptions(QLocalServer::UserAccessOption);
    if (!m_server.listen(name()))
        return false;
    connect(&m_server, &QLocalServer::newConnection, this, [this] {
        while (QLocalSocket *socket = m_server.nextPendingConnection()) {
            connect(socket, &QLocalSocket::readyRead, this, [this, socket] {
                if (!socket->canReadLine())
                    return;
                const QString line = QString::fromUtf8(socket->readLine()).trimmed();
                socket->disconnectFromServer();
                if (line.startsWith(QLatin1String("show")))
                    emit shown(line.mid(4).trimmed());
            });
            connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
        }
    });
    return true;
}

void Instance::focus() {
    // The window class (app id) is "coolpilot"
    if (!qEnvironmentVariableIsEmpty("HYPRLAND_INSTANCE_SIGNATURE")) {
        // Lua-based Hyprland first, the older command if that fails
        if (QProcess::execute(QStringLiteral("hyprctl"), {QStringLiteral("dispatch"), QStringLiteral("hl.dsp.focus({ window = \"class:^coolpilot$\" })")}) != 0)
            QProcess::execute(QStringLiteral("hyprctl"), {QStringLiteral("dispatch"), QStringLiteral("focuswindow"), QStringLiteral("class:^coolpilot$")});
    } else if (!qEnvironmentVariableIsEmpty("SWAYSOCK")) {
        QProcess::execute(QStringLiteral("swaymsg"), {QStringLiteral("[app_id=\"^coolpilot$\"] focus")});
    }
}
