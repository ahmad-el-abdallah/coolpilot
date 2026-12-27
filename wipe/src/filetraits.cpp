#include "filetraits.h"

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <linux/fiemap.h>
#include <linux/fs.h>
#include <linux/msdos_fs.h>
#include <sys/ioctl.h>
#include <sys/xattr.h>
#include <unistd.h>

namespace {

constexpr quint32 NTFS_READ_ONLY = 0x1, NTFS_HIDDEN = 0x2, NTFS_COMPRESSED = 0x800;
const char *const NTFS_ATTRIBUTE = "system.ntfs_attrib";

void addRange(QVector<Range> &ranges, qint64 start, qint64 end) {
    if (end <= start)
        return;
    if (!ranges.isEmpty() && start <= ranges.last().end)
        ranges.last().end = qMax(ranges.last().end, end);
    else
        ranges << Range{start, end};
}

} // namespace

bool readLayout(int fd, qint64 size, bool flush, Layout *layout) {
    layout->ranges.clear();
    layout->traits = {};
    const DosFlags flags = readDosFlags(fd);
    layout->traits.compressed = flags.compressed;
    // Names are only listed, never read. NTFS keeps a download's origin as
    // user.Zone.Identifier, and no overwrite of the contents reaches it.
    char names[4096];
    const ssize_t length = flistxattr(fd, names, sizeof(names));
    for (ssize_t at = 0; at < length; at += strlen(names + at) + 1)
        layout->traits.attributes |= strncmp(names + at, "user.", 5) == 0;
    if (length < 0 && errno == ERANGE)
        layout->traits.attributes = true;
    if (size <= 0)
        return true;

    constexpr int batch = 128;
    alignas(fiemap) char buffer[sizeof(fiemap) + batch * sizeof(fiemap_extent)];
    auto *map = reinterpret_cast<fiemap *>(buffer);
    quint64 offset = 0;
    bool supported = true;
    for (bool last = false; !last && offset < quint64(size);) {
        memset(buffer, 0, sizeof(buffer));
        map->fm_start = offset;
        map->fm_length = FIEMAP_MAX_OFFSET - offset;
        map->fm_flags = flush ? FIEMAP_FLAG_SYNC : 0;
        map->fm_extent_count = batch;
        if (ioctl(fd, FS_IOC_FIEMAP, map) != 0) {
            if (errno == EIO || errno == EINTR)
                return false;
            supported = false;
            break;
        }
        if (map->fm_mapped_extents == 0)
            break;
        for (quint32 i = 0; i < map->fm_mapped_extents; ++i) {
            const fiemap_extent &extent = map->fm_extents[i];
            layout->traits.compressed |= bool(extent.fe_flags & FIEMAP_EXTENT_ENCODED);
            layout->traits.shared |= bool(extent.fe_flags & FIEMAP_EXTENT_SHARED);
            layout->traits.inlined |= bool(extent.fe_flags & (FIEMAP_EXTENT_DATA_INLINE | FIEMAP_EXTENT_DATA_TAIL));
            last = extent.fe_flags & FIEMAP_EXTENT_LAST;
            const quint64 end = extent.fe_logical + extent.fe_length;
            if (extent.fe_logical < quint64(size))
                addRange(layout->ranges, qint64(extent.fe_logical), qint64(qMin(end, quint64(size))));
            if (end <= offset)
                last = true; // A driver that doesn't advance would loop forever.
            offset = end;
        }
    }
    if (supported && !layout->ranges.isEmpty())
        return true;

    // FAT, exFAT, tmpfs and FUSE have no extent map. Finding the holes is
    // enough there: none of them compresses or shares. A file with contents
    // but no extents keeps them in the filesystem's own records.
    if (flush && fdatasync(fd) != 0)
        return false;
    layout->ranges.clear();
    for (qint64 at = 0; at < size;) {
        const qint64 data = lseek(fd, at, SEEK_DATA);
        if (data < 0) {
            if (errno != ENXIO)
                layout->ranges = {{0, size}};
            break;
        }
        qint64 hole = lseek(fd, data, SEEK_HOLE);
        if (hole <= data)
            hole = size;
        addRange(layout->ranges, data, qMin(hole, size));
        at = hole;
    }
    layout->traits.inlined |= supported && !layout->ranges.isEmpty();
    // ntfs-3g can't say whether a file lives in its 1 kB record, so any that
    // would fit counts as if it did.
    layout->traits.inlined |= !supported && flags.ntfs && size <= 1024;
    return true;
}

DosFlags readDosFlags(int fd) {
    quint32 flags = 0;
    if (fgetxattr(fd, NTFS_ATTRIBUTE, &flags, sizeof(flags)) == sizeof(flags))
        return {true, bool(flags & NTFS_READ_ONLY), bool(flags & NTFS_HIDDEN), bool(flags & NTFS_COMPRESSED)};
    // Only FAT answers this ioctl; its number means nothing elsewhere.
    if (ioctl(fd, FAT_IOCTL_GET_ATTRIBUTES, &flags) == 0)
        return {false, bool(flags & ATTR_RO), bool(flags & ATTR_HIDDEN), false};
    return {};
}

bool clearDosReadOnly(int fd) {
    quint32 flags = 0;
    if (fgetxattr(fd, NTFS_ATTRIBUTE, &flags, sizeof(flags)) != sizeof(flags) || !(flags & NTFS_READ_ONLY))
        return true;
    flags &= ~NTFS_READ_ONLY;
    return fsetxattr(fd, NTFS_ATTRIBUTE, &flags, sizeof(flags), 0) == 0;
}

bool statOf(int folder, const char *name, struct statx *info) {
    return statx(folder, name ? name : "", AT_SYMLINK_NOFOLLOW | AT_NO_AUTOMOUNT | (name ? 0 : AT_EMPTY_PATH),
                 STATX_BASIC_STATS | STATX_BTIME | STATX_MNT_ID, info) == 0;
}

qint64 nanoseconds(const statx_timestamp &time) {
    return time.tv_sec * 1000000000LL + time.tv_nsec;
}

QByteArray procPath(int fd) {
    return "/proc/self/fd/" + QByteArray::number(fd);
}

void Fd::reset(int fd) {
    if (m_fd >= 0)
        close(m_fd);
    m_fd = fd;
}
