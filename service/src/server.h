#pragma once
#include <QLocalServer>
#include <QObject>

// One JSON object per line each way over a Unix socket.
//   request: {"method": "POST", "path": "/api/fans/mode", "body": {...}}   ("text" instead of "body" for a body that
//   isn't JSON) answer:  {"status": 200, "body": {...}}
// Only root and the user CoolPilot was installed for may ask (SO_PEERCRED).
class Server : public QObject {
    Q_OBJECT
public:
    Server(const QString &socketPath, uint allowedUser, QObject *parent = nullptr);
    bool listen(QString *why);

    static constexpr int MAX_LINE = 1024 * 1024;
    static constexpr int MaxConnections = 64;
    static constexpr int IdleSeconds = 120;
    static constexpr int RefusedSeconds = 5;

private:
    void accept();
    QString m_socketPath;
    uint m_allowedUser;
    QLocalServer m_server;
    int m_open = 0;
};
