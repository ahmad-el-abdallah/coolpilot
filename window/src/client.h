#pragma once

#include <QJSEngine>
#include <QJSValue>
#include <QJsonObject>
#include <QJsonValue>
#include <QObject>
#include <QPointer>
#include <functional>

// Every request to the CoolPilot service goes through here, so the way to reach it can change in one
// place: the service's Unix socket (one JSON line each way, one connection per request, so a slow call
// never holds up a poll). Vibe, Omo Agent and Wipe & recover are answered in the window itself (src/tools/).
class Client : public QObject {
    Q_OBJECT
    // The window can be seen. Nothing polls while it can't (set by main.cpp).
    Q_PROPERTY(bool seen READ seen NOTIFY seenChanged)
public:
    // data is the JSON answer (an object or an array); error is empty when it worked.
    using Done = std::function<void(const QJsonValue &data, const QString &error)>;

    explicit Client(const QString &socket, QObject *parent = nullptr);
    QString socketPath() const { return m_socket; }
    // The default path of the service's socket
    static QString defaultSocket();
    bool seen() const { return m_seen; }
    void setSeen(bool seen) {
        if (seen != m_seen) {
            m_seen = seen;
            emit seenChanged();
        }
    }
    // Where the answers for QML are turned into JavaScript values.
    void setEngine(QJSEngine *engine) { m_engine = engine; }
    // For QML: GET or POST `path`; done(data, error) gets the answer, error is "" when it worked.
    // `owner` is the item asking: when it is gone (a page that was closed) nobody is called.
    Q_INVOKABLE void call(QObject *owner, const QString &method, const QString &path, const QVariant &body,
                          const QJSValue &done);
    // A wipe is running (the window asks before it closes then)
    Q_INVOKABLE bool wipeRunning() const;
    Q_INVOKABLE bool vmRunning() const; // is one being made?
    // A drive is being copied, scanned or restored from (the same)
    Q_INVOKABLE bool recoverRunning() const;
    // Opens a link in the user's browser. main.cpp takes the graphics settings it gave this window away
    // after the first frame, so the browser gets the user's own environment.
    Q_INVOKABLE static void openInBrowser(const QString &url);

    // `context` ends the wait: nothing is called once it is gone.
    void get(const QString &path, QObject *context, Done done, int timeoutMs = 5000);
    void post(const QString &path, const QJsonObject &body, QObject *context, Done done, int timeoutMs = 30000);

signals:
    void seenChanged();

private:
    void send(const QByteArray &method, const QString &path, const QByteArray &body, QObject *context, const Done &done,
              int timeoutMs);
    void sendSocket(const QByteArray &method, const QString &path, const QByteArray &body, QObject *context,
                    const Done &done, int timeoutMs);
    QString notRunning(const QString &why) const;

    QString m_socket;
    bool m_seen = false;
    QJSEngine *m_engine = nullptr;
};
