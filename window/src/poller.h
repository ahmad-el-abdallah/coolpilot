#pragma once

#include <QObject>
#include <QTimer>
#include <QVariant>

class Client;

// Asks the service for one address again and again, for the QML pages: `data` is the last good
// answer. It only asks while `active` is true and the window can be seen, never while an earlier
// question is still open, and it asks at once when it becomes allowed to.
class Poller : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString path READ path WRITE setPath NOTIFY pathChanged)
    Q_PROPERTY(int interval MEMBER m_interval NOTIFY intervalChanged)
    Q_PROPERTY(bool active MEMBER m_active WRITE setActive NOTIFY activeChanged)
    Q_PROPERTY(QVariant data READ data NOTIFY dataChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
    Q_PROPERTY(bool loaded READ loaded NOTIFY dataChanged)
public:
    explicit Poller(QObject *parent = nullptr);
    static Client *client; // set once by main.cpp

    QVariant data() const { return m_data; }
    QString error() const { return m_error; }
    bool loaded() const { return m_loaded; }
    QString path() const { return m_path; }
    // A new address starts again: the old answer is dropped, and so is a reply to the old question still on its way.
    void setPath(const QString &path);
    void setActive(bool active);
    // Ask now (not while an earlier question is open). The answer can also be set from outside, for
    // pages that get the new state back from what they post.
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void put(const QVariant &data);

signals:
    void pathChanged();
    void intervalChanged();
    void activeChanged();
    void dataChanged();
    void errorChanged();

private:
    void update();

    QString m_path;
    int m_interval = 10000;
    bool m_active = false;
    bool m_running = false;
    bool m_loaded = false;
    bool m_busy = false;
    int m_generation = 0; // counts address changes
    QVariant m_data;
    QString m_error;
    QTimer m_timer;
};
