#pragma once

#include <QJsonObject>
#include <QString>
#include <QVector>

#include <QByteArray>

#include <atomic>

// A read-only look for deleted files, with The Sleuth Kit's `fls` and `icat`. Both open the image
// for reading only, and nothing here writes anywhere. Scans a filesystem (an image file, or a
// drive the user is allowed to read), never a path the page names for writing.
//
// What it can tell, proved in tests/disk-proof on ext4, NTFS, exFAT and FAT32 images:
//  - NTFS, exFAT, FAT: a deleted file stays listed, and its contents are there until the space is used;
//  - ext4: the kernel clears the inode on delete, so there is nothing to list;
//  - after CoolPilot wiped the space, the entry is still listed but its contents carry the wipe tag,
//    so it is called Wiped. Space overwritten by any other tool looks like intact contents: the scan
//    can't tell, and says "may still be there", never "recoverable".
struct DeletedFile {
    // "recoverable": the contents read back and none of the blocks carries the wipe tag.
    // "partly": some blocks do. "wiped": every block read carries it. "unreadable": the contents
    // could not be read back (the name is all that is left). "unknown": under 16 bytes, too small to
    // carry a tag, so a wipe can't be told apart from what it was.
    enum class State { Recoverable, Partly, Wiped, Unreadable, Unknown };

    QString name; // the path inside the filesystem; for NTFS often only an orphan number
    QByteArray inode;
    qint64 size = 0;
    State state = State::Unreadable;

    static QString stateId(State state);
};

struct DeletedScanOptions {
    // The tools to run, by name or path. Tests point them at stand-ins.
    QString fls = "fls";
    QString icat = "icat";
    int limit = 500;         // files listed at most; the rest only counted
    qint64 look = 16 * 4096; // bytes read back from each file: 16 blocks
    int timeoutSeconds = 600;
};

struct DeletedScanResult {
    QVector<DeletedFile> files;
    qint64 total = 0; // all deleted files found, listed or not
    bool truncated = false;
    QString error; // empty when the scan ran
    qint64 recoverable = 0, partly = 0, wiped = 0, unreadable = 0,
           unknown = 0; // over all of `total`, as far as they were read
};

// For the page and --json: the files in the order found, and the counts.
QJsonObject toJson(const DeletedScanResult &result);

DeletedScanResult scanDeleted(const QByteArray &image, const DeletedScanOptions &options = {},
                              const std::atomic_bool *cancel = nullptr);
