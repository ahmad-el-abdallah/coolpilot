#pragma once

#include <QByteArray>
#include <QByteArrayList>
#include <QString>
#include <QVector>

#include <sys/types.h>

// One thing sitting in a trash folder. Only the top level of each trash is
// looked at, so listing is quick and never follows a link.
struct TrashItem {
    QByteArray path;     // the trashed item itself (inside files/, or a $R file)
    QByteArray infoPath; // the record that goes with it: .trashinfo, or the $I file
    QString name;
    QString origin;      // where it was deleted from, when the record says
    QString deleted;     // ISO date and time, when the record says
    QString where;       // "home", or the drive's mount point, or the SID's folder
    QString kind;        // "freedesktop" or "windows"
    QString type;        // file, folder, link or special
    qint64 bytes = 0;    // a file's size; a folder's contents are not added up
};

struct TrashListing {
    QVector<TrashItem> items;
    bool truncated = false;
};

// Looks in the user's own trash folders and nowhere else:
//  - homeTrash (the user's own, normally ~/.local/share/Trash);
//  - on each drive in `tops`: .Trash-<uid>, and .Trash/<uid> when .Trash is
//    a real folder with the sticky bit;
//  - on each drive: $RECYCLE.BIN, every SID folder inside it that the user can
//    read and write (Windows ids don't map to Linux users, so being allowed to
//    delete there is the only test there is).
// A folder that is a link, or (for the first two) not owned by `uid`, is skipped.
// The uid is the helper's own and never comes from the page.
TrashListing findTrash(const QByteArray &homeTrash, const QByteArrayList &tops, uid_t uid, int limit = 2000);

// The record that goes with a path when it is a direct child of a trash's
// files/ folder, or a $R file in a recycle bin; empty otherwise.
QByteArray trashInfoFor(const QByteArray &path, const QByteArray &homeTrash, uid_t uid);

// Whether a path is a trash folder itself, or the files/ or info/ folder of one.
// Wiping those would leave the records behind, so only the items are wiped.
bool isTrashFolder(const QByteArray &path, const QByteArray &homeTrash, uid_t uid);
