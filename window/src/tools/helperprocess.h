// One of CoolPilot's own helpers (coolpilot-wipe, coolpilot-recover), started as the user when it is first needed. It
// speaks JSON lines: one command per line in, one event per line out. When its input closes it stops what it runs,
// cleans up and ends.
#pragma once

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QProcessEnvironment>
#include <functional>

class QProcess;
class QTimer;

namespace usertools {

class HelperProcess : public QObject {
public:
    using Answer = std::function<void(const QJsonObject &reply, const QString &error)>;

    // program: "coolpilot-wipe"; called: how the messages name it, "wipe helper"; folder: where it is in the source
    // ("wipe"); override: the variable that names another one, for tests
    HelperProcess(const QString &program, const QString &called, const QString &folder, const char *override);

    QString find() const; // "" when it isn't installed
    bool running() const;
    void start(); // nothing when it runs already; throws Refusal
    void send(const QJsonObject &command);
    // Sends a command with a number, "req"; `then` gets what answer() is given for it, or why nothing came
    void ask(QJsonObject command, const Answer &then);
    bool answer(int req, const QJsonObject &reply, const QString &error);
    void shutdown();

    std::function<QProcessEnvironment()> environment;
    std::function<void()> started, stopped;
    std::function<void(const QJsonObject &event)> event;

    static QString userName();
    static QString userHome();
    // Only what a helper needs; the window's own variables stay with the window
    static QProcessEnvironment plainEnvironment(const QString &home);

private:
    struct Waiter {
        Answer then;
        QTimer *timer = nullptr;
    };
    void ended();

    QString m_program, m_called, m_folder;
    const char *m_override;
    QProcess *m_process = nullptr;
    QByteArray m_buffer;
    int m_lastRequest = 0;
    QHash<int, Waiter> m_waiting;
};

} // namespace usertools
