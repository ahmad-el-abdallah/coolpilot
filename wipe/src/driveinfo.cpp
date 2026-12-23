#include "driveinfo.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>

#include <fcntl.h>
#include <sys/stat.h>

namespace {

FsKind kindOf(const QString &type) {
    static const QSet<QString> inPlace{"ext2", "ext3", "ext4", "xfs", "jfs", "ntfs", "ntfs3",
                                       "exfat", "vfat", "msdos"};
    // f2fs and nilfs2 append every write somewhere new, which comes to the same.
    static const QSet<QString> copyOnWrite{"btrfs", "bcachefs", "zfs", "f2fs", "nilfs2"};
    static const QSet<QString> memory{"tmpfs", "ramfs"};
    static const QSet<QString> network{"nfs", "nfs4", "cifs", "smb3", "smbfs", "9p", "afs", "ceph", "davfs",
                                       "virtiofs", "vboxsf", "lustre", "gfs2", "ocfs2", "fuse.sshfs", "fuse.rclone",
                                       "fuse.gvfsd-fuse", "fuse.glusterfs", "fuse.s3fs", "fuse.curlftpfs",
                                       "fuse.kio-fuse"};
    if (inPlace.contains(type))
        return FsKind::InPlace;
    if (copyOnWrite.contains(type))
        return FsKind::CopyOnWrite;
    if (memory.contains(type))
        return FsKind::Memory;
    if (network.contains(type))
        return FsKind::Network;
    return FsKind::Unknown;
}

// mountinfo writes a space, tab, newline or backslash as \ and three octal digits.
QByteArray unescape(const QByteArray &field) {
    QByteArray text;
    for (int i = 0; i < field.size(); ++i) {
        bool octal = false;
        const int code = field[i] == '\\' ? field.mid(i + 1, 3).toInt(&octal, 8) : 0;
        if (octal) {
            text += char(code);
            i += 3;
        } else {
            text += field[i];
        }
    }
    return text;
}

// Of several drives under one filesystem, the least predictable decides.
Media weaker(Media a, Media b) {
    static const auto rank = [](Media media) {
        switch (media) {
        case Media::Hdd: return 3;
        case Media::Ssd: return 2;
        case Media::Flash: return 1;
        default: return 0;
        }
    };
    return rank(a) < rank(b) ? a : b;
}

} // namespace

bool DriveInfo::stableInodes() const {
    return kind != FsKind::Unknown && kind != FsKind::Network && fsType != "vfat" && fsType != "msdos"
           && fsType != "exfat";
}

Verdict verdictFor(const DriveInfo &drive, const FileTraits &traits) {
    switch (drive.kind) {
    case FsKind::Network: return {Level::Deleted, Reason::NetworkDrive, false};
    case FsKind::Unknown: return {Level::Deleted, Reason::UnknownFilesystem, false};
    default: break;
    }
    if (traits.shared)
        return {Level::Deleted, Reason::SharedContents, false};
    if (drive.kind == FsKind::CopyOnWrite) {
        if (drive.trimsOnDelete && !drive.inAFile && !drive.layered)
            return {Level::Cleaned, Reason::CopyOnWriteTrimmed, false};
        return {Level::Deleted, Reason::CopyOnWrite, false};
    }
    if (traits.compressed)
        return {Level::Deleted, Reason::Compressed, false};
    if (drive.kind == FsKind::Memory)
        return {Level::Cleaned, Reason::InMemory, true};
    if (drive.inAFile)
        return {Level::Cleaned, Reason::DriveInAFile, true};
    if (drive.media == Media::Ssd)
        return {Level::Cleaned, Reason::SsdSpareArea, true};
    if (drive.media == Media::Flash)
        return {Level::Cleaned, Reason::FlashSpareArea, true};
    if (drive.media != Media::Hdd)
        return {Level::Cleaned, Reason::DriveTypeUnknown, true};
    if (drive.usb)
        return {Level::Cleaned, Reason::UsbHardDisk, true};
    if (drive.shingled)
        return {Level::Cleaned, Reason::ShingledDrive, true};
    if (drive.layered)
        return {Level::Cleaned, Reason::LayeredVolume, true};
    if (drive.journalsData)
        return {Level::Cleaned, Reason::JournaledData, true};
    if (traits.inlined)
        return {Level::Cleaned, Reason::SmallFile, true};
    if (traits.attributes)
        return {Level::Cleaned, Reason::ExtraData, true};
    return {Level::Wiped, Reason::OverwrittenInPlace, true};
}

DriveProbe::DriveProbe(const QString &root) : m_root(root) {
    for (const QByteArray &line : read("/proc/self/mountinfo").split('\n')) {
        const QList<QByteArray> fields = line.split(' ');
        const int dash = fields.indexOf("-");
        if (dash < 6 || fields.size() < dash + 4)
            continue;
        DriveInfo drive;
        drive.mountId = fields[0].toULongLong();
        drive.mountPoint = unescape(fields[4]);
        drive.fsType = QString::fromUtf8(fields[dash + 1]);
        drive.source = unescape(fields[dash + 2]);
        describe(drive, fields[2], fields[5].split(',') + fields[dash + 3].split(','));
        m_drives.insert(drive.mountId, drive);
        m_order << drive.mountId;
    }
}

void DriveProbe::describe(DriveInfo &drive, const QByteArray &number, const QList<QByteArray> &options) const {
    // ntfs-3g and the old exFAT driver both mount as "fuseblk"; udev knows
    // which filesystem is really on the partition.
    if (drive.fsType == "fuseblk")
        if (const QByteArray type = udevValue(number, "ID_FS_TYPE"); !type.isEmpty())
            drive.fsType = QString::fromUtf8(type);

    drive.kind = kindOf(drive.fsType);
    drive.readOnly = options.contains("ro");
    drive.journalsData = options.contains("data=journal");
    if (drive.kind == FsKind::Memory)
        drive.media = Media::Memory;
    if (drive.kind != FsKind::InPlace && drive.kind != FsKind::CopyOnWrite)
        return;

    const QByteArray name = blockName(drive.source, number);
    if (name.isEmpty())
        return;
    const Block below = block(name);
    drive.media = below.media;
    drive.encrypted = below.encrypted;
    drive.layered = below.layered;
    drive.inAFile = below.inAFile;
    drive.usb = below.usb && below.media == Media::Hdd;
    drive.canTrim = below.canTrim;
    drive.shingled = below.media == Media::Hdd && below.canTrim;
    for (const QByteArray &option : options)
        if (below.canTrim && (option == "discard" || option.startsWith("discard=")))
            drive.trimsOnDelete = true;
}

// The kernel's name for the device under a mount. btrfs reports a made-up
// device number, so its device node, /dev/mapper/root -> ../dm-0, comes first.
QByteArray DriveProbe::blockName(const QByteArray &source, const QByteArray &number) const {
    if (source.startsWith("/dev/")) {
        const QString node = QFileInfo(m_root + QFile::decodeName(source)).canonicalFilePath();
        const QByteArray name = QFile::encodeName(QFileInfo(node).fileName());
        if (!name.isEmpty() && QFileInfo::exists(m_root + "/sys/class/block/" + QFile::decodeName(name)))
            return name;
    }
    const QString link = QFileInfo(m_root + "/sys/dev/block/" + QString::fromLatin1(number)).canonicalFilePath();
    return QFile::encodeName(QFileInfo(link).fileName());
}

DriveProbe::Block DriveProbe::block(const QByteArray &name, int depth) const {
    Block found;
    const QString path = QFileInfo(m_root + "/sys/class/block/" + QFile::decodeName(name)).canonicalFilePath();
    if (path.isEmpty() || depth > 8)
        return found;

    // A partition's queue is its disk's.
    const QString disk = QFileInfo::exists(path + "/partition") ? QFileInfo(path).path() : path;
    found.canTrim = read(disk.mid(m_root.size()) + "/queue/discard_max_bytes").trimmed().toULongLong() > 0;

    const QByteArray uuid = read(path.mid(m_root.size()) + "/dm/uuid").trimmed();
    found.encrypted = uuid.startsWith("CRYPT-") || uuid.startsWith("VERACRYPT-");
    found.layered = uuid.startsWith("LVM-") && (uuid.endsWith("-real") || uuid.endsWith("-tpool") || uuid.endsWith("-cow"));

    const QStringList slaves = QDir(path + "/slaves").entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::System);
    if (!slaves.isEmpty()) {
        bool first = true;
        for (const QString &slave : slaves) {
            const Block below = block(QFile::encodeName(slave), depth + 1);
            found.media = first ? below.media : weaker(found.media, below.media);
            found.encrypted |= below.encrypted;
            found.layered |= below.layered;
            found.inAFile |= below.inAFile;
            found.usb |= below.usb;
            first = false;
        }
        return found;
    }

    if (QFileInfo::exists(disk + "/loop/backing_file")) {
        found.inAFile = true;
        return found;
    }
    found.usb = disk.contains("/usb");
    found.media = diskMedia(QFile::encodeName(QFileInfo(disk).fileName()), disk);
    return found;
}

Media DriveProbe::diskMedia(const QByteArray &name, const QString &path) const {
    const QString inside = path.mid(m_root.size());
    if (name.startsWith("mmcblk"))
        return Media::Flash;
    // A virtual or network disk is a file or a volume somewhere else.
    for (const char *prefix : {"vd", "xvd", "nbd", "rbd"})
        if (name.startsWith(prefix))
            return Media::Unknown;
    const bool removable = read(inside + "/removable").trimmed() == "1";
    if (read(inside + "/queue/rotational").trimmed() != "1")
        return name.startsWith("nvme") || !removable ? Media::Ssd : Media::Flash;

    // "Rotational" is also what the kernel says when a drive doesn't answer,
    // as most USB sticks and some USB SSDs don't, so over USB only a real
    // rotation speed counts.
    if (!path.contains("/usb"))
        return Media::Hdd;
    if (udevValue(read(inside + "/dev").trimmed(), "ID_ATA_ROTATION_RATE_RPM").toInt() > 1)
        return Media::Hdd;
    const QByteArray page = read(inside + "/device/vpd_pgb1");
    if (page.size() >= 6 && ((uchar(page[4]) << 8) | uchar(page[5])) >= 0x0401)
        return Media::Hdd;
    return removable ? Media::Flash : Media::Unknown;
}

QByteArray DriveProbe::read(const QString &path) const {
    QFile file(m_root + path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

QByteArray DriveProbe::udevValue(const QByteArray &number, const QByteArray &key) const {
    const QByteArray prefix = "E:" + key + "=";
    for (const QByteArray &line : read("/run/udev/data/b" + QString::fromLatin1(number)).split('\n'))
        if (line.startsWith(prefix))
            return line.mid(prefix.size()).trimmed();
    return {};
}

QVector<DriveInfo> DriveProbe::all() const {
    QVector<DriveInfo> drives;
    for (const quint64 id : m_order)
        drives << m_drives[id];
    return drives;
}

DriveInfo DriveProbe::driveAt(const QByteArray &mountPoint) const {
    // A later mount covers an earlier one at the same place.
    for (auto id = m_order.crbegin(); id != m_order.crend(); ++id)
        if (m_drives[*id].mountPoint == mountPoint)
            return m_drives[*id];
    return {};
}

DriveInfo DriveProbe::driveFor(const QByteArray &path) const {
    struct statx info {};
    if (statx(AT_FDCWD, path.constData(), AT_SYMLINK_NOFOLLOW | AT_NO_AUTOMOUNT, STATX_MNT_ID, &info) != 0)
        return {};
    return drive(info.stx_mnt_id);
}
