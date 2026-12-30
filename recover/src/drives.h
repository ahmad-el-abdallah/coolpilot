#pragma once

#include <QJsonArray>
#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>

// The drives of this computer, through UDisks2, which asks for the password when one is opened.
namespace drives {

struct Drive {
    QString id;     // "sdb"
    QString object; // UDisks2's name for it
    QString name;   // what is printed on it: "WDC WD10EZEX"
    QString serial;
    qint64 size = 0;
    QString media; // "hdd", "ssd" or "flash"
    bool usb = false;
    bool trim = false;          // it may throw deleted data away
    bool system = false;        // this computer runs from it
    QStringList mounted;        // UDisks2's names of its mounted partitions
    QJsonArray parts;           // for the page: {kind, label, size, mountPoint}
    QJsonObject toJson() const; // with "chance": good | uncertain | poor | none
};

QList<Drive> list(QString *error);

// Unmounts what is mounted, then opens the whole drive for reading only and for nobody else at the same time.
// Calls `then` with a file descriptor (the caller closes it), or -1 and why not.
void open(const Drive &drive, QObject *context, const std::function<void(int fd, const QString &error)> &then);

} // namespace drives
