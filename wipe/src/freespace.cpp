#include "freespace.h"

#include <QRandomGenerator>
#include <QSet>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#include "filetraits.h"
#include "noise.h"

namespace {

constexpr qint64 chunkSize = 4 << 20;
// How much is written between a push to the drive and a look at what is left.
constexpr qint64 checkEvery = 64 << 20;

qint64 now() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// What a normal user can write, or -1.
qint64 available(const QByteArray &folder, qint64 *keptBySystem = nullptr) {
    struct statvfs volume {};
    if (statvfs(folder.constData(), &volume) != 0)
        return -1;
    if (keptBySystem)
        *keptBySystem = qint64(volume.f_bfree - volume.f_bavail) * qint64(volume.f_frsize);
    return qint64(volume.f_bavail) * qint64(volume.f_frsize);
}

QByteArray randomSuffix() {
    static const char letters[] = "abcdefghijklmnopqrstuvwxyz0123456789";
    QByteArray text;
    for (int i = 0; i < 8; ++i)
        text += letters[QRandomGenerator::system()->bounded(36)];
    return text;
}

// Deletes what is directly inside a folder, never following a link. Returns
// the number of things that stayed.
int emptyFolder(int folder) {
    const int copy = openat(folder, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    DIR *entries = copy < 0 ? nullptr : fdopendir(copy);
    if (!entries)
        return 1;
    QByteArrayList names;
    while (const dirent *entry = readdir(entries))
        if (strcmp(entry->d_name, ".") && strcmp(entry->d_name, ".."))
            names << entry->d_name;
    closedir(entries);
    int stayed = 0;
    for (const QByteArray &name : std::as_const(names))
        stayed += unlinkat(folder, name.constData(), 0) != 0;
    return stayed;
}

bool isLeftoverName(const QByteArray &name) {
    return name.startsWith(leftoverPrefix) && name.size() > int(sizeof(leftoverPrefix));
}

} // namespace

FreeSpaceWiper::FreeSpaceWiper(FreeSpaceOptions options) : m_options(std::move(options)) {
    if (!m_options.write)
        m_options.write = [](int fd, const void *data, size_t size, off_t at) { return pwrite(fd, data, size, at); };
}

void FreeSpaceWiper::report(bool always) {
    const qint64 time = now();
    if (!onProgress || (!always && time - m_lastReport < 100))
        return;
    m_lastReport = time;
    onProgress(m_progress);
}

FreeSpaceResult FreeSpaceWiper::run() {
    using End = FreeSpaceResult::End;
    FreeSpaceResult result;
    const QByteArray &folder = m_options.folder;
    auto fail = [&](int error) {
        result.end = End::Failed;
        result.error = error;
        return result;
    };

    const qint64 start = available(folder);
    if (start < 0)
        return fail(errno);
    m_progress = {};
    m_progress.bytesTotal = qMax<qint64>(0, start - m_options.reserve);
    if (m_options.reserve > 0 && m_progress.bytesTotal == 0) {
        result.end = End::Reserve;
        result.cleaned = true;
        result.freeAfter = start;
        return result;
    }

    const Fd base(open(folder.constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    if (!base.valid())
        return fail(errno);
    const QByteArray name = QByteArray(leftoverPrefix) + randomSuffix();
    if (mkdirat(base.get(), name.constData(), 0700) != 0)
        return fail(errno);
    Fd dir(openat(base.get(), name.constData(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
    if (!dir.valid()) {
        const int error = errno;
        unlinkat(base.get(), name.constData(), AT_REMOVEDIR);
        return fail(error);
    }
    m_progress.path = folder;
    report(true);

    const Noise noise;
    const Buffer data(new quint64[chunkSize / 8]);
    qint64 place = 0, sinceCheck = 0, headroom = m_progress.bytesTotal;
    int index = 0;
    result.end = End::Failed;
    bool done = false;

    // Pushes what is in memory to the drive and looks at what is left.
    // Returns false when this is where the wiping ends.
    auto checkpoint = [&](int fd) {
        sinceCheck = 0;
        if (fdatasync(fd) != 0) {
            if (errno == ENOSPC || errno == EDQUOT) {
                result.end = End::Full;
            } else {
                result.error = errno;
                result.end = End::Failed;
            }
            return false;
        }
        const qint64 left = available(folder);
        if (left >= 0)
            headroom = left - m_options.reserve;
        if (m_options.reserve > 0 && left >= 0 && left <= m_options.reserve) {
            result.end = End::Reserve;
            return false;
        }
        if (m_options.metadataLow && m_options.metadataLow()) {
            result.end = End::MetadataLow;
            return false;
        }
        return true;
    };

    while (!done) {
        char file[32];
        snprintf(file, sizeof(file), "fill-%05d", index++);
        Fd fd(openat(dir.get(), file, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600));
        if (!fd.valid()) {
            if (errno == ENOSPC) {
                result.end = End::Full;
            } else {
                result.error = errno;
                result.end = End::Failed;
            }
            break;
        }
        qint64 inFile = 0;
        bool fileFull = false;
        while (!done && !fileFull && inFile < m_options.fileSize) {
            if (m_stop) {
                result.end = End::Stopped;
                done = true;
                break;
            }
            // Closer to the end, look more often, so the reserve isn't overshot.
            if (sinceCheck >= (headroom < (1LL << 30) ? chunkSize : checkEvery) && !checkpoint(fd.get())) {
                done = true;
                break;
            }
            const qint64 size = qMin(chunkSize, m_options.fileSize - inFile);
            noise.fill(data.get(), (size + 7) / 8, quint64(place), quint64(inFile));
            for (qint64 sent = 0; sent < size;) {
                const ssize_t count = m_options.write(fd.get(), reinterpret_cast<const char *>(data.get()) + sent,
                                                      size_t(size - sent), off_t(inFile));
                if (count < 0 && errno == EINTR)
                    continue;
                if (count <= 0) {
                    const int error = count < 0 ? errno : EIO;
                    if (error == ENOSPC) {
                        result.end = End::Full;
                        done = true;
                    } else if (error == EFBIG && inFile > 0) {
                        fileFull = true; // As large as this filesystem allows; the next one goes on.
                    } else {
                        result.end = End::Failed;
                        result.error = error;
                        done = true;
                    }
                    break;
                }
                sent += count;
                inFile += count;
                place += count;
                sinceCheck += count;
                result.written += count;
                m_progress.bytesDone = result.written;
                report();
            }
        }
        // The last of this file has to reach the drive too; a full drive says so here.
        if (fd.valid() && fdatasync(fd.get()) != 0) {
            if (!done)
                result.end = errno == ENOSPC || errno == EDQUOT ? End::Full : End::Failed;
            if (!done && result.end == End::Failed)
                result.error = errno;
            done = true;
        }
    }

    if (result.end == End::Full)
        result.unwritable = qMax<qint64>(0, available(folder));

    // Always give the space back, however it ended.
    int stayed = emptyFolder(dir.get());
    stayed += fsync(dir.get()) != 0 && errno != EINVAL && errno != ENOTSUP;
    dir.reset();
    const bool removed = stayed == 0 && unlinkat(base.get(), name.constData(), AT_REMOVEDIR) == 0;
    fsync(base.get());
    result.cleaned = removed;
    if (!removed) {
        result.leftover = folder + "/" + name;
        if (!result.error)
            result.error = errno;
    }
    result.freeAfter = qMax<qint64>(0, available(folder, &result.keptBySystem));
    m_progress.bytesDone = result.written;
    report(true);
    return result;
}

QVector<Leftover> findLeftovers(const QByteArrayList &folders) {
    QVector<Leftover> found;
    QSet<QByteArray> seen;
    for (const QByteArray &folder : folders) {
        DIR *entries = opendir(folder.constData());
        if (!entries)
            continue;
        QByteArrayList names;
        while (const dirent *entry = readdir(entries))
            if (isLeftoverName(entry->d_name))
                names << entry->d_name;
        closedir(entries);
        for (const QByteArray &name : std::as_const(names)) {
            const QByteArray path = (folder == "/" ? QByteArray() : folder) + "/" + name;
            struct stat info {};
            if (lstat(path.constData(), &info) != 0 || !S_ISDIR(info.st_mode)
                || seen.contains(QByteArray::number(qulonglong(info.st_dev)) + ":" + QByteArray::number(qulonglong(info.st_ino))))
                continue;
            seen.insert(QByteArray::number(qulonglong(info.st_dev)) + ":" + QByteArray::number(qulonglong(info.st_ino)));
            Leftover leftover;
            leftover.path = path;
            if (DIR *inside = opendir(path.constData())) {
                const int fd = dirfd(inside);
                while (const dirent *entry = readdir(inside)) {
                    struct stat file {};
                    if (fstatat(fd, entry->d_name, &file, AT_SYMLINK_NOFOLLOW) == 0 && S_ISREG(file.st_mode)) {
                        leftover.bytes += qint64(file.st_blocks) * 512;
                        ++leftover.files;
                    }
                }
                closedir(inside);
            }
            found << leftover;
        }
    }
    return found;
}

bool removeLeftover(const QByteArray &path, int *error) {
    auto refuse = [&](int code) {
        if (error)
            *error = code;
        return false;
    };
    const int slash = path.lastIndexOf('/');
    if (slash < 0 || !isLeftoverName(path.mid(slash + 1)))
        return refuse(EINVAL);
    const QByteArray parent = slash == 0 ? QByteArray("/") : path.left(slash);
    const Fd base(open(parent.constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    if (!base.valid())
        return refuse(errno);
    const QByteArray name = path.mid(slash + 1);
    Fd dir(openat(base.get(), name.constData(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
    if (!dir.valid())
        return refuse(errno);
    // Only the files this app makes; a folder inside means it isn't one of ours.
    if (emptyFolder(dir.get()) != 0)
        return refuse(ENOTEMPTY);
    fsync(dir.get());
    dir.reset();
    if (unlinkat(base.get(), name.constData(), AT_REMOVEDIR) != 0)
        return refuse(errno);
    fsync(base.get());
    return true;
}
