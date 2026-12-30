#define FUSE_USE_VERSION 31
#include "drivefile.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <fuse.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

namespace {

DriveFile *self() { return static_cast<DriveFile *>(fuse_get_context()->private_data); }

int attributes(const char *path, struct stat *s, fuse_file_info *) {
    *s = {};
    s->st_uid = getuid();
    s->st_gid = getgid();
    s->st_nlink = 1;
    if (strcmp(path, "/") == 0) {
        s->st_mode = S_IFDIR | 0500;
        return 0;
    }
    qint64 from = 0, size = 0;
    if (!self()->find(path + 1, &from, &size)) return -ENOENT;
    s->st_mode = S_IFREG | 0400;
    s->st_size = size;
    s->st_blocks = size / 512;
    return 0;
}

int list(const char *, void *buffer, fuse_fill_dir_t fill, off_t, fuse_file_info *, fuse_readdir_flags) {
    fill(buffer, "drive.img", nullptr, 0, fuse_fill_dir_flags(0));
    return 0;
}

int openFile(const char *path, fuse_file_info *file) {
    qint64 from = 0, size = 0;
    if (!self()->find(path + 1, &from, &size)) return -ENOENT;
    if ((file->flags & O_ACCMODE) != O_RDONLY) return -EROFS;
    file->direct_io =
        1; // the kernel keeps the drive's own blocks already, and a bad block must not spoil its neighbours
    return 0;
}

int readFile(const char *path, char *buffer, size_t length, off_t at, fuse_file_info *) {
    qint64 from = 0, size = 0;
    if (!self()->find(path + 1, &from, &size)) return -ENOENT;
    if (at >= size) return 0;
    return self()->read(buffer, size_t(std::min<qint64>(qint64(length), size - at)), from + at);
}

void unmount(const QString &folder) { QProcess::execute(QStringLiteral("fusermount3"), {"-u", "-z", "-q", folder}); }

} // namespace

DriveFile::DriveFile(int fd, const QString &folder) : m_fd(fd), m_folder(folder) { m_size = lseek(fd, 0, SEEK_END); }

DriveFile::~DriveFile() {
    if (m_fuse) {
        // Ends the connection even when another program still has the file open; unmounting alone would wait for it.
        struct stat info{};
        if (stat(QFile::encodeName(m_folder).constData(), &info) == 0) {
            QFile abort(QString("/sys/fs/fuse/connections/%1/abort").arg(minor(info.st_dev)));
            if (abort.open(QIODevice::WriteOnly)) abort.write("1");
        }
        unmount(m_folder);
        m_thread.join();
        fuse_destroy(m_fuse);
    }
    QDir().rmdir(m_folder);
}

bool DriveFile::start(QString *error) {
    if (m_size <= 0) {
        *error = "The drive has no size.";
        return false;
    }
    if (!QDir().mkpath(m_folder)) {
        *error = "Can't make the folder " + m_folder;
        return false;
    }
    chmod(QFile::encodeName(m_folder).constData(), 0700);
    static const fuse_operations operations = [] {
        fuse_operations o{};
        o.getattr = attributes;
        o.readdir = list;
        o.open = openFile;
        o.read = readFile;
        return o;
    }();
    char name[] = "coolpilot-recover", option[] = "-oro,nosuid,nodev,noexec,fsname=coolpilot-recover";
    char *arguments[] = {name, option, nullptr};
    fuse_args args = FUSE_ARGS_INIT(2, arguments);
    m_fuse = fuse_new(&args, &operations, sizeof operations, this);
    fuse_opt_free_args(&args);
    if (!m_fuse || fuse_mount(m_fuse, QFile::encodeName(m_folder).constData()) != 0) {
        if (m_fuse) fuse_destroy(m_fuse);
        m_fuse = nullptr;
        *error = "The drive can't be shown to the recovery programs (FUSE isn't available).";
        return false;
    }
    m_thread = std::thread([f = m_fuse] { fuse_loop(f); });
    return true;
}

bool DriveFile::find(const char *name, qint64 *from, qint64 *size) const {
    if (strcmp(name, "drive.img") == 0) {
        *from = 0;
        *size = m_size;
        return true;
    }
    long long a = 0, n = 0;
    int end = 0;
    if (sscanf(name, "part-%lld-%lld.img%n", &a, &n, &end) != 2 || end == 0 || name[end] != '\0') return false;
    if (a < 0 || n <= 0 || a > m_size || n > m_size - a) return false;
    *from = a;
    *size = n;
    return true;
}

int DriveFile::read(char *buffer, size_t length, qint64 at) {
    size_t done = 0;
    while (done < length) {
        const ssize_t n = pread(m_fd, buffer + done, length - done, off_t(at + qint64(done)));
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) {
            const int why = errno;
            // An unplugged drive answers with ordinary read errors, but it has no size any more.
            if (why == ENODEV || why == ENXIO || why == ENOMEDIUM || lseek(m_fd, 0, SEEK_END) <= 0) m_gone = true;
            if (done > 0) break; // hand over what there is; the next question meets the bad place itself
            ++m_badReads;
            return -why;
        }
        if (n == 0) { // find() never lets a question go past the end, so the drive has become shorter: it is gone
            m_gone = true;
            if (done == 0) return -EIO;
            break;
        }
        done += size_t(n);
    }
    const qint64 reached = at + qint64(done);
    if (reached > m_furthest) m_furthest = reached;
    return int(done);
}

void DriveFile::cleanUp(const QString &parent) {
    for (const QString &name : QDir(parent).entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::System)) {
        const pid_t owner = name.toInt();
        if (owner <= 0 || kill(owner, 0) == 0 || errno != ESRCH) continue;
        unmount(parent + '/' + name);
        QDir().rmdir(parent + '/' + name);
    }
}
