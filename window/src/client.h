#pragma once

#include <QJsonObject>
#include <QJSValue>
#include <QJsonValue>
#include <QNetworkAccessManager>
#include <QJSEngine>
#include <QObject>
#include <QPointer>
#include <functional>

// Every request to the CoolPilot service goes through here, so the way to reach it can change in one
// place (phase 3 of docs/native-rewrite-plan.md moves it from HTTP to a socket).
//
// The service wants the token that its start page carries, and a Host of 127.0.0.1:<port>. Qt sends the
// right Host by itself. A token the service no longer accepts (it was reinstalled) is read again once.
class Client : public QObject {
    Q_OBJECT
    Q_PROPERTY(int port READ port CONSTANT)
    // The window can be seen. Nothing polls while it can't (set by main.cpp).
    Q_PROPERTY(bool seen READ seen NOTIFY seenChanged)
public:
    // data is the JSON answer (an object or an array); error is empty when it worked.
    using Done = std::function<void(const QJsonValue &data, const QString &error)>;

    explicit Client(int port, QObject *parent = nullptr);
    int port() const { return m_port; }
    QString base() const { return QStringLiteral("http://127.0.0.1:%1").arg(m_port); }
    bool seen() const { return m_seen; }
    void setSeen(bool seen) { if (seen != m_seen) { m_seen = seen; emit seenChanged(); } }
    // Where the answers for QML are turned into JavaScript values.
    void setEngine(QJSEngine *engine) { m_engine = engine; }
    // For QML: GET or POST `path`; done(data, error) gets the answer, error is "" when it worked.
    // `owner` is the item asking: when it is gone (a page that was closed) nobody is called.
    Q_INVOKABLE void call(QObject *owner, const QString &method, const QString &path, const QVariant &body, const QJSValue &done);
    // The same page in the browser, for what the window doesn't have yet.
    Q_INVOKABLE QString pageUrl(const QString &id) const { return base() + QStringLiteral("/#/") + id; }
    // Opens a link in the user's browser. main.cpp takes the graphics settings it gave this window away
    // after the first frame, so the browser gets the user's own environment.
    Q_INVOKABLE static void openInBrowser(const QString &url);

    // `context` ends the wait: nothing is called once it is gone.
    void get(const QString &path, QObject *context, Done done, int timeoutMs = 5000);
    void post(const QString &path, const QJsonObject &body, QObject *context, Done done, int timeoutMs = 30000);

signals:
    void seenChanged();

private:
    void send(const QByteArray &method, const QString &path, const QByteArray &body, QObject *context, const Done &done, int timeoutMs, bool again);
    void withToken(std::function<void(const QString &token, const QString &error)> then);
    QString notRunning(const QString &why) const;

    int m_port;
    bool m_seen = false;
    QJSEngine *m_engine = nullptr;
    QNetworkAccessManager m_network;
    QString m_token;
    QList<std::function<void(const QString &, const QString &)>> m_waiting;
};
