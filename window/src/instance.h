// One CoolPilot window at a time. The first window listens on a per-user local socket; a second start tells it (with
// the page asked for) and exits. The first brings itself to the front: on Wayland a window can't raise itself, so the
// compositor is asked.
#pragma once
#include <QLocalServer>
#include <QObject>
#include <QString>

class Instance : public QObject {
    Q_OBJECT
public:
    // The socket name: COOLPILOT_WINDOW_INSTANCE (tests), else coolpilot-window-<uid>
    static QString name();
    // True when another window answered (it was told to show `page`); the caller exits 0.
    static bool tellRunning(const QString &page);
    // Listens; `shown(page)` is emitted for every later start. False if the name can't be taken (then there is just no
    // single-instance).
    bool listen();
    // Asks the compositor to focus the window (Hyprland, Sway); GNOME and KDE raise it themselves
    static void focus();

signals:
    void shown(const QString &page);

private:
    QLocalServer m_server;
};
