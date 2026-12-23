#include "wiper.h"

#include <QElapsedTimer>
#include <QRandomGenerator>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <linux/fs.h>
#include <memory>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/syscall.h>
#include <unistd.h>

#include "filetraits.h"
#include "noise.h"

namespace {

constexpr qint64 chunkSize = 4 << 20;
// How much may wait in memory before it is pushed to the drive. It keeps the
// progress honest, and a stop from waiting behind gigabytes of writes.
constexpr qint64 flushEvery = 64 << 20;

// A name that says nothing, as long as the old one so it covers it in
// filesystems that keep names in place.
QByteArray randomName(int length) {
    static const char letters[] = "abcdefghijklmnopqrstuvwxyz0123456789";
    QByteArray name;
    for (int i = qBound(12, length, 200); i > 0; --i)
        name += letters[QRandomGenerator::system()->bounded(36)];
    return name;
}

bool sameFile(const struct statx &a, const struct statx &b) {
    return a.stx_ino == b.stx_ino && a.stx_dev_major == b.stx_dev_major && a.stx_dev_minor == b.stx_dev_minor;
}

// Renames without ever replacing something that is already there.
bool renameNew(int folder, const QByteArray &from, const QByteArray &to) {
    if (renameat2(folder, from.constData(), folder, to.constData(), RENAME_NOREPLACE) == 0)
        return true;
    if (errno != EINVAL && errno != ENOSYS)
        return false;
    struct statx info {};
    if (statOf(folder, to.constData(), &info)) {
        errno = EEXIST;
        return false;
    }
    return renameat(folder, from.constData(), folder, to.constData()) == 0;
}

bool isEmptyFolder(int fd) {
    const int copy = openat(fd, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    DIR *entries = copy < 0 ? nullptr : fdopendir(copy);
    if (!entries)
        return false;
    bool empty = true;
    while (const dirent *entry = readdir(entries))
        empty &= !strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..");
    closedir(entries);
    return empty;
}

qint64 now() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// Nothing to sync to on filesystems that answer EINVAL.
bool syncFolder(int fd) {
    return fsync(fd) == 0 || errno == EINVAL || errno == ENOTSUP || errno == EBADF;
}

} // namespace

qint64 ItemResult::count(Problem::State state) const {
    return std::count_if(problems.begin(), problems.end(), [&](const Problem &problem) { return problem.state == state; });
}

struct Wiper::Job {
    const ScanItem &item;
    ItemResult &result;
    DriveInfo drive;
    qint64 cluster = 4096;

    bool fail(const QByteArray &path, Problem::State state, Reason reason, int error = 0) {
        ++result.problemCount;
        // What was damaged matters most, so it is never the part left out.
        if (result.problems.size() < ScanItem::shown || state != Problem::State::Untouched)
            result.problems << Problem{path, state, reason, error};
        return false;
    }
    bool refused(const QByteArray &path, Problem::State state = Problem::State::Untouched) {
        const int error = errno;
        return fail(path, state, Reason::SystemError, error);
    }
};

Wiper::Wiper(WipeOptions options) : m_options(std::move(options)) {
    if (!m_options.drives)
        m_options.drives = [](quint64 id) { return DriveProbe().drive(id); };
    if (!m_options.write)
        m_options.write = [](int fd, const void *data, size_t size, off_t at) { return pwrite(fd, data, size, at); };
    if (!m_options.read)
        m_options.read = [](int fd, void *data, size_t size, off_t at) { return pread(fd, data, size, at); };
}

void Wiper::report(bool always) {
    const qint64 time = now();
    if (!onProgress || (!always && time - m_lastReport < 100))
        return;
    m_lastReport = time;
    onProgress(m_progress);
}

QVector<ItemResult> Wiper::run(const QVector<ScanItem> &items) {
    m_progress = {};
    for (const ScanItem &item : items) {
        if (item.blocked())
            continue;
        m_progress.bytesTotal += item.work * 2;
        m_progress.filesTotal += item.files;
    }

    QVector<ItemResult> results;
    for (int i = 0; i < items.size(); ++i) {
        const ScanItem &item = items[i];
        ItemResult result;
        result.path = item.path;
        result.expected = item.files;
        result.level = item.verdict.level;
        if (item.blocked()) {
            results << result;
            continue;
        }
        if (m_stop) {
            result.stopped = true;
            results << result;
            continue;
        }
        m_progress.item = i;
        m_progress.path = item.path;
        report(true);

        Job job{item, result, m_options.drives(item.root.mountId), 4096};
        const int slash = item.path.lastIndexOf('/');
        const QByteArray folderPath = slash == 0 ? QByteArray("/") : item.path.left(slash);
        struct statvfs volume {};
        if (statvfs(folderPath.constData(), &volume) == 0 && volume.f_bsize > 0)
            job.cluster = std::clamp<qint64>(qint64(volume.f_bsize), 512, 2 << 20);

        // The drive has to be the one that was reviewed, promising no less.
        const Verdict before = verdictFor(item.drive), after = verdictFor(job.drive);
        const Fd folder(open(folderPath.constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
        if (job.drive.mountPoint != item.drive.mountPoint || job.drive.source != item.drive.source
            || job.drive.readOnly || after.level < before.level || after.overwrite != before.overwrite) {
            job.fail(item.path, Problem::State::Untouched, Reason::ChangedSinceReview);
        } else if (!folder.valid()) {
            job.refused(item.path);
        } else {
            result.complete = wipeNode(job, folder.get(), item.root, item.path);
            if (result.complete && !syncFolder(folder.get())) {
                job.refused(item.path, Problem::State::Emptied);
                result.complete = false;
            }
        }
        result.stopped = m_stop && !result.complete;
        results << result;
    }
    report(true);
    return results;
}

bool Wiper::wipeNode(Job &job, int folder, const Node &node, const QByteArray &path) {
    if (m_stop)
        return false;
    if (node.skip != Reason::None)
        return job.fail(path, Problem::State::Untouched, node.skip);

    struct statx info {};
    if (!statOf(folder, node.name.constData(), &info))
        return errno == ENOENT ? job.fail(path, Problem::State::Untouched, Reason::ChangedSinceReview) : job.refused(path);
    if (node.type != Node::Type::File && !node.matches(info, job.drive.stableInodes()))
        return job.fail(path, Problem::State::Untouched, Reason::ChangedSinceReview);
    if (node.readOnly && !unlock(job, folder, node, path))
        return false;

    bool done = false;
    if (node.type == Node::Type::Folder) {
        done = wipeFolder(job, folder, node, path);
    } else if (node.type == Node::Type::File) {
        m_progress.path = path;
        report();
        const qint64 before = m_progress.bytesDone;
        done = wipeFile(job, folder, node, path);
        // Whatever happened to it, this file's share of the bar is over.
        m_progress.bytesDone = before + node.work * 2;
    } else {
        Fd held(openat(folder, node.name.constData(), O_PATH | O_NOFOLLOW | O_CLOEXEC));
        done = held.valid() ? remove(job, folder, node, path, held, Problem::State::Untouched) : job.refused(path);
    }
    if (node.type != Node::Type::Folder) {
        ++m_progress.filesDone;
        if (done)
            ++job.result.removed;
        report();
    }
    return done;
}

// Gives the owner their write permission back, and clears Windows' read-only
// flag, but only after the user agreed to it.
bool Wiper::unlock(Job &job, int folder, const Node &node, const QByteArray &path) {
    if (!m_options.clearReadOnly)
        return job.fail(path, Problem::State::Untouched, Reason::ReadOnlyKept);
    const Fd held(openat(folder, node.name.constData(), O_PATH | O_NOFOLLOW | O_CLOEXEC));
    struct statx info {};
    if (!held.valid() || !statOf(held.get(), nullptr, &info))
        return job.refused(path);
    if (!node.matches(info, job.drive.stableInodes()))
        return job.fail(path, Problem::State::Untouched, Reason::ChangedSinceReview);
    const mode_t wanted = (info.stx_mode & 07777) | (node.type == Node::Type::Folder ? 0700 : 0600);
    if (chmod(procPath(held.get()).constData(), wanted) != 0)
        return job.refused(path);
    const Fd fd(open(procPath(held.get()).constData(), O_RDONLY | O_NONBLOCK | O_NOCTTY | O_CLOEXEC));
    return (fd.valid() && clearDosReadOnly(fd.get())) || job.refused(path);
}

bool Wiper::wipeFile(Job &job, int folder, const Node &node, const QByteArray &path) {
    const Problem::State untouched = Problem::State::Untouched;
    // A drive where nothing is promised gets a plain delete, so its file only
    // has to be held, not opened for writing.
    const bool deleteOnly = job.drive.kind == FsKind::Network || job.drive.kind == FsKind::Unknown;
    Fd fd(openat(folder, node.name.constData(),
                 (deleteOnly ? O_PATH : O_RDWR | O_NONBLOCK | O_NOCTTY) | O_NOFOLLOW | O_CLOEXEC));
    struct statx info {};
    if (!fd.valid())
        return errno == ELOOP ? job.fail(path, untouched, Reason::ChangedSinceReview) : job.refused(path);
    if (!statOf(fd.get(), nullptr, &info))
        return job.refused(path);
    // Another name of a file wiped a moment ago is the same file, now empty.
    const bool emptied = node.names > 1 && info.stx_size == 0 && job.drive.stableInodes();
    if (!node.matches(info, job.drive.stableInodes()))
        return job.fail(path, untouched, Reason::ChangedSinceReview);
    if (deleteOnly)
        return remove(job, folder, node, path, fd, untouched);

    if (!emptied) {
        bool touched = false;
        if (!overwrite(job, fd.get(), node, path, &touched))
            return false;
        if (ftruncate(fd.get(), 0) != 0)
            return job.refused(path, touched ? Problem::State::PartlyOverwritten : untouched);
    }
    return remove(job, folder, node, path, fd, Problem::State::Emptied);
}

// Overwrites the contents where they are and reads them back. Returns true
// with nothing written when the review said this file can't be overwritten.
bool Wiper::overwrite(Job &job, int fd, const Node &node, const QByteArray &path, bool *touched) {
    struct stat info {};
    if (fstat(fd, &info) != 0)
        return job.refused(path);
    Layout layout;
    if (node.verdict.overwrite || node.verdict.level > Level::Deleted) {
        if (!readLayout(fd, info.st_size, true, &layout))
            return job.refused(path);
        // The file may have been compressed or snapshotted since the review.
        const Verdict verdict = verdictFor(job.drive, layout.traits);
        if (verdict.level < node.verdict.level || verdict.overwrite != node.verdict.overwrite)
            return job.fail(path, Problem::State::Untouched, Reason::ChangedSinceReview);
    }
    if (!node.verdict.overwrite || info.st_size == 0)
        return true;

    // The rest of the last cluster can hold a piece of an earlier file, so go
    // to its end. A file kept inside a filesystem record has no cluster, and
    // growing it would move it out and leave the old record behind.
    const qint64 clusterEnd = (info.st_size + job.cluster - 1) / job.cluster * job.cluster;
    if (!layout.traits.inlined && !layout.ranges.isEmpty() && layout.ranges.last().end == info.st_size)
        layout.ranges.last().end = clusterEnd;

    const Noise noise;
    const Buffer data(new quint64[chunkSize / 8]);
    const Buffer back(new quint64[chunkSize / 8]);
    auto partly = [&](int error) {
        return job.fail(path, *touched ? Problem::State::PartlyOverwritten : Problem::State::Untouched, Reason::SystemError, error);
    };

    qint64 waiting = 0;
    // FAT ends at 4 GiB minus one byte, in the middle of a cluster.
    qint64 written = 0;
    for (const Range &range : std::as_const(layout.ranges)) {
        for (qint64 at = range.start; at < range.end;) {
            const qint64 size = qMin(chunkSize, range.end - at);
            noise.fill(data.get(), (size + 7) / 8, quint64(at));
            for (qint64 sent = 0; sent < size;) {
                if (m_stop) {
                    if (*touched) {
                        fdatasync(fd);
                        return job.fail(path, Problem::State::PartlyOverwritten, Reason::None);
                    }
                    return false;
                }
                const ssize_t count = m_options.write(fd, reinterpret_cast<const char *>(data.get()) + sent,
                                                      size_t(size - sent), at + sent);
                if (count < 0 && errno == EINTR)
                    continue;
                if (count < 0 && at + sent >= info.st_size && (errno == EFBIG || errno == ENOSPC))
                    break; // Everything the file had is overwritten.
                if (count <= 0)
                    return partly(count < 0 ? errno : EIO);
                *touched = true;
                sent += count;
                written = at + sent;
                m_progress.bytesDone += count;
                waiting += count;
            }
            if (waiting >= flushEvery) {
                if (fdatasync(fd) != 0)
                    return partly(errno);
                waiting = 0;
            }
            report();
            at += size;
        }
    }
    if (fdatasync(fd) != 0)
        return partly(errno);
    // Drop the copy in memory, so the comparison reads the drive.
    posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED);

    for (const Range &range : std::as_const(layout.ranges)) {
        const qint64 end = qMin(range.end, written);
        for (qint64 at = range.start; at < end;) {
            const qint64 size = qMin(chunkSize, range.end - at);
            const qint64 wanted = qMin(size, end - at);
            noise.fill(data.get(), (size + 7) / 8, quint64(at));
            for (qint64 got = 0; got < wanted;) {
                if (m_stop)
                    return job.fail(path, Problem::State::PartlyOverwritten, Reason::None);
                const ssize_t count = m_options.read(fd, reinterpret_cast<char *>(back.get()) + got, size_t(wanted - got), at + got);
                if (count < 0 && errno == EINTR)
                    continue;
                if (count <= 0)
                    return partly(count < 0 ? errno : EIO);
                got += count;
                m_progress.bytesDone += count;
            }
            if (memcmp(data.get(), back.get(), size_t(wanted)) != 0)
                return job.fail(path, Problem::State::PartlyOverwritten, Reason::VerifyFailed);
            report();
            at += size;
        }
    }

    struct stat after {};
    if (fstat(fd, &after) != 0)
        return partly(errno);
    if (after.st_size > qMax(clusterEnd, info.st_size))
        return job.fail(path, Problem::State::PartlyOverwritten, Reason::StillBeingWritten);
    return true;
}

// Swaps the name for a random one, then deletes. The rename happens first and
// is checked afterwards: if another file had taken the name, it gets it back.
bool Wiper::remove(Job &job, int folder, const Node &node, const QByteArray &path, Fd &held, Problem::State state) {
    struct statx mine {}, there {};
    if (!statOf(held.get(), nullptr, &mine))
        return job.refused(path, state);
    const bool isFolder = node.type == Node::Type::Folder;
    QByteArray name = node.name;
    const bool rename = job.drive.kind != FsKind::Network && job.drive.kind != FsKind::Unknown;
    if (rename) {
        name = randomName(int(node.name.size()));
        if (!renameNew(folder, node.name, name))
            return job.refused(path, state);
    }
    if (!statOf(folder, name.constData(), &there) || !sameFile(mine, there)) {
        if (rename)
            renameNew(folder, name, node.name);
        return job.fail(path, state, Reason::ChangedSinceReview);
    }
    // FUSE and NFS keep a hidden copy of a file that is deleted while open.
    held.reset();
    if (unlinkat(folder, name.constData(), isFolder ? AT_REMOVEDIR : 0) == 0)
        return true;
    const int error = errno;
    if (rename)
        renameNew(folder, name, node.name);
    if (isFolder && (error == ENOTEMPTY || error == EEXIST))
        return job.fail(path, Problem::State::Untouched, Reason::NewFilesInside);
    return job.fail(path, state, Reason::SystemError, error);
}

bool Wiper::wipeFolder(Job &job, int folder, const Node &node, const QByteArray &path) {
    Fd fd(openat(folder, node.name.constData(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
    struct statx info {};
    if (!fd.valid() || !statOf(fd.get(), nullptr, &info))
        return job.refused(path);
    if (!node.matches(info, job.drive.stableInodes()))
        return job.fail(path, Problem::State::Untouched, Reason::ChangedSinceReview);

    bool all = true;
    for (const Node &child : node.children) {
        if (m_stop)
            return false;
        all &= wipeNode(job, fd.get(), child, path + "/" + child.name);
    }
    if (!syncFolder(fd.get()))
        return job.refused(path);
    if (!all || m_stop)
        return false;
    if (!isEmptyFolder(fd.get()))
        return job.fail(path, Problem::State::Untouched, Reason::NewFilesInside);
    return remove(job, folder, node, path, fd, Problem::State::Untouched);
}
