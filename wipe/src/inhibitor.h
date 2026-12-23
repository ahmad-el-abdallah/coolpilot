#pragma once

#include <QDBusUnixFileDescriptor>
#include <QString>

// Keeps the computer from going to sleep while it lives, through logind. The
// lock is the file descriptor: it ends with this object, or if the app dies.
class SleepInhibitor {
public:
    explicit SleepInhibitor(const QString &reason);

    bool active() const { return m_descriptor.isValid(); }

private:
    QDBusUnixFileDescriptor m_descriptor;
};
