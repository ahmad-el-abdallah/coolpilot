#include "userfiles.h"

#include "pyformat.h"

#include <QDateTime>
#include <QFileInfo>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <grp.h>
#include <pwd.h>
#include <sys/fsuid.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace userFiles {

namespace {

FileFailure failure(int err, const QString &path) {
    FileFailure f;
    f.err = err;
    f.reason = QString::fromLocal8Bit(std::strerror(err));
    f.message = QStringLiteral("[Errno %1] %2: %3").arg(err).arg(f.reason, py::repr(path));
    return f;
}

// The thread's file rights are the user's while this lives (nothing happens when we aren't root, or for root).
class AsUser {
public:
    explicit AsUser(uint uid) {
        if (::geteuid() != 0 || uid == 0) return;
        const passwd *pw = ::getpwuid(uid);
        if (!pw) {
            m_failed = true;   // a user we can't name: refuse, never carry on as root
            return;
        }
        m_active = true;
        const int n = ::getgroups(0, nullptr);
        m_groups.resize(n > 0 ? static_cast<size_t>(n) : 0);
        if (n > 0) m_groups.resize(static_cast<size_t>(::getgroups(n, m_groups.data())));
        ::setgroups(0, nullptr);   // root's own groups don't open the user's files
        m_gid = static_cast<gid_t>(::setfsgid(pw->pw_gid));
        m_uid = static_cast<uid_t>(::setfsuid(uid));
    }
    ~AsUser() {
        if (!m_active) return;
        ::setfsuid(m_uid);
        ::setfsgid(m_gid);
        ::setgroups(m_groups.size(), m_groups.data());
    }
    AsUser(const AsUser &) = delete;
    AsUser &operator=(const AsUser &) = delete;
    bool failed() const { return m_failed; }

private:
    bool m_active = false, m_failed = false;
    uid_t m_uid = 0;
    gid_t m_gid = 0;
    std::vector<gid_t> m_groups;
};

// mkdir -p: the folders that are missing are made (the user's, since the rights are)
void makeFolders(const QString &folder) {
    if (folder.isEmpty() || QFileInfo(folder).isDir()) return;
    const QString up = QFileInfo(folder).absolutePath();
    if (up != folder) makeFolders(up);
    if (::mkdir(QFile::encodeName(folder).constData(), 0777 & ~022) != 0 && errno != EEXIST) throw failure(errno, folder);
}

std::optional<QByteArray> slurp(int fd) {
    QByteArray out;
    char buf[8192];
    for (;;) {
        const ssize_t n = ::read(fd, buf, sizeof buf);
        if (n < 0) {
            if (errno == EINTR) continue;
            return std::nullopt;
        }
        if (n == 0) return out;
        out.append(buf, static_cast<qsizetype>(n));
    }
}

}  // namespace

std::optional<QString> read(const QString &path, uint uid) {
    AsUser rights(uid);
    if (rights.failed()) return std::nullopt;
    const int fd = ::open(QFile::encodeName(path).constData(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return std::nullopt;
    const auto data = slurp(fd);
    ::close(fd);
    return data ? std::optional<QString>(QString::fromUtf8(*data)) : std::nullopt;
}

void write(const QString &path, const QString &text, uint uid) {
    AsUser rights(uid);
    if (rights.failed()) throw failure(EPERM, path);
    makeFolders(QFileInfo(path).absolutePath());
    const int fd = ::open(QFile::encodeName(path).constData(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666 & ~022);
    if (fd < 0) throw failure(errno, path);
    const QByteArray bytes = text.toUtf8();
    qsizetype done = 0;
    while (done < bytes.size()) {
        const ssize_t n = ::write(fd, bytes.constData() + done, static_cast<size_t>(bytes.size() - done));
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) {
            const int e = errno;
            ::close(fd);
            throw failure(e, path);
        }
        done += n;
    }
    ::close(fd);
}

void remove(const QString &path, uint uid) {
    AsUser rights(uid);
    if (rights.failed()) throw failure(EPERM, path);
    if (::unlink(QFile::encodeName(path).constData()) != 0 && errno != ENOENT) throw failure(errno, path);
}

QString backUp(const QString &path, uint uid) {
    const QString copy = QStringLiteral("%1.bak.%2").arg(path).arg(QDateTime::currentSecsSinceEpoch());
    AsUser rights(uid);
    if (rights.failed()) throw failure(EPERM, path);
    const int in = ::open(QFile::encodeName(path).constData(), O_RDONLY | O_CLOEXEC);
    if (in < 0) throw failure(errno, path);
    const auto data = slurp(in);
    struct stat st {};
    ::fstat(in, &st);
    ::close(in);
    if (!data) throw failure(EIO, path);
    const int out = ::open(QFile::encodeName(copy).constData(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, st.st_mode & 0777);
    if (out < 0) throw failure(errno, copy);
    qsizetype done = 0;
    while (done < data->size()) {
        const ssize_t n = ::write(out, data->constData() + done, static_cast<size_t>(data->size() - done));
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) {
            const int e = errno;
            ::close(out);
            throw failure(e, copy);
        }
        done += n;
    }
    ::fchmod(out, st.st_mode & 0777);   // the copy keeps the original's mode, whatever the umask said
    ::close(out);
    return copy;
}

}  // namespace userFiles
