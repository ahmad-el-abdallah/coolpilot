#pragma once

#include <QHash>
#include <QString>
#include <QVector>

#include <functional>

#include "verdict.h"

enum class Media { Unknown, Hdd, Ssd, Flash, Memory };

// What the filesystem does with a write to an existing file.
enum class FsKind { InPlace, CopyOnWrite, Memory, Network, Unknown };

// One mounted filesystem and the hardware under it.
struct DriveInfo {
    quint64 mountId = 0;
    QByteArray mountPoint;
    QByteArray source;
    QString fsType;
    FsKind kind = FsKind::Unknown;
    Media media = Media::Unknown;
    bool readOnly = false;
    // LUKS or VeraCrypt is somewhere below the filesystem.
    bool encrypted = false;
    // The drive takes TRIM, and the filesystem sends it by itself on delete.
    bool canTrim = false;
    bool trimsOnDelete = false;
    // A hard disk that takes TRIM remaps its sectors (shingled recording).
    // Behind a USB adapter, which hides whether the disk moves data around.
    bool usb = false;
    bool shingled = false;
    bool layered = false;      // LVM thin volumes and snapshots
    bool inAFile = false;      // a disk image
    bool journalsData = false; // ext4 mounted with data=journal

    // FAT makes up its inode numbers as it goes, so they can't identify a
    // file a minute later.
    bool stableInodes() const;
};

// What one file's own layout adds to what its drive can do.
struct FileTraits {
    bool compressed = false;
    bool shared = false;
    bool inlined = false;
    // Extended attributes or NTFS streams. Overwriting the contents leaves them.
    bool attributes = false;
};

Verdict verdictFor(const DriveInfo &drive, const FileTraits &traits = {});

// The drive with a mount id. Tests use their own, to stand a temp folder in
// for any drive.
using DriveSource = std::function<DriveInfo(quint64 mountId)>;

// Reads the mount table, sysfs and udev's database. It opens no drive and
// needs no rights. Tests hand it a folder that stands in for /.
class DriveProbe {
public:
    explicit DriveProbe(const QString &root = {});

    // The mount with this id, as statx reports it for a file.
    DriveInfo drive(quint64 mountId) const { return m_drives.value(mountId); }
    bool contains(quint64 mountId) const { return m_drives.contains(mountId); }
    // Every mount, in the order the kernel lists them.
    QVector<DriveInfo> all() const;
    DriveInfo driveAt(const QByteArray &mountPoint) const;
    // The mount a path is on, or a drive with no mount point.
    DriveInfo driveFor(const QByteArray &path) const;

private:
    struct Block {
        Media media = Media::Unknown;
        bool encrypted = false;
        bool layered = false;
        bool inAFile = false;
        bool usb = false;
        bool canTrim = false;
    };
    QByteArray blockName(const QByteArray &source, const QByteArray &number) const;
    Block block(const QByteArray &name, int depth = 0) const;
    Media diskMedia(const QByteArray &name, const QString &path) const;
    QByteArray read(const QString &path) const;
    QByteArray udevValue(const QByteArray &number, const QByteArray &key) const;
    void describe(DriveInfo &drive, const QByteArray &number, const QList<QByteArray> &options) const;

    QString m_root;
    QHash<quint64, DriveInfo> m_drives;
    QVector<quint64> m_order;
};
