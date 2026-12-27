#include "scanner.h"

#include "filetraits.h"

#include <QDir>
#include <QFile>
#include <QHash>

#include <algorithm>
#include <cerrno>
#include <climits>
#include <cstdlib>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

// Each level holds a folder open, and a real tree is nowhere near this deep.
constexpr int MAXIMUM_DEPTH = 400;

// Every file the user's programs have open, by path, with the program's name.
// The links are only read, never followed, so a dead network drive can't hang it.
QHash<QByteArray, QString> openFiles() {
    QHash<QByteArray, QString> found;
    const QString self = QString::number(getpid());
    for (const QString &pid : QDir("/proc").entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        if (!pid[0].isDigit() || pid == self)
            continue;
        const QByteArray folder = "/proc/" + pid.toLatin1() + "/fd";
        DIR *files = opendir(folder.constData());
        if (!files)
            continue;
        QString name;
        while (const dirent *entry = readdir(files)) {
            char target[PATH_MAX];
            const ssize_t length = readlinkat(dirfd(files), entry->d_name, target, sizeof(target));
            if (length <= 0 || target[0] != '/')
                continue;
            if (name.isEmpty()) {
                QFile comm("/proc/" + pid + "/comm");
                name = comm.open(QIODevice::ReadOnly) ? QString::fromUtf8(comm.readAll().trimmed()) : pid;
            }
            found.insert(QByteArray(target, length), name);
        }
        closedir(files);
    }
    return found;
}

} // namespace

bool Node::matches(const struct statx &info, bool stableInodes) const {
    const mode_t kind = info.stx_mode & S_IFMT;
    const Type now = kind == S_IFREG ? Type::File
                     : kind == S_IFDIR ? Type::Folder
                     : kind == S_IFLNK ? Type::Link
                                       : Type::Special;
    if (now != type || info.stx_mnt_id != mountId || info.stx_dev_major != deviceMajor
        || info.stx_dev_minor != deviceMinor)
        return false;
    // A new file can be given a deleted one's inode number, but not its birth.
    if (birth && (info.stx_mask & STATX_BTIME) && nanoseconds(info.stx_btime) != birth)
        return false;
    if (stableInodes)
        return info.stx_ino == inode;
    return type == Type::Folder || (qint64(info.stx_size) == size && nanoseconds(info.stx_mtime) == modified);
}

struct Scanner::Walk {
    ScanItem &item;
    const std::atomic_bool *cancel;
    Verdict base;
    // Hard-linked files, and how many of their names were found inside.
    struct Names {
        quint32 all = 0;
        quint32 inside = 0;
    };
    QHash<quint64, Names> linked;
    bool anyContents = false;

    void skip(Node &node, const QByteArray &path, Reason reason) {
        node.skip = reason;
        ++item.skipped;
        if (item.skippedPaths.size() < ScanItem::shown)
            item.skippedPaths.append(qMakePair(path, reason));
    }
};

Scanner::Scanner(const QByteArray &home, DriveSource drives)
    : m_home(home.isEmpty() ? QFile::encodeName(QDir::homePath()) : home), m_drives(std::move(drives)) {
    if (!m_drives)
        m_drives = [probe = DriveProbe()](quint64 id) mutable {
            if (!probe.contains(id)) // Mounted since.
                probe = DriveProbe();
            return probe.drive(id);
        };
    if (char *real = realpath(m_home.constData(), nullptr)) {
        m_home = real;
        free(real);
    }
}

QByteArray Scanner::itemPath(const QByteArray &given) {
    QByteArray path = given;
    if (path.isEmpty() || path.contains('\0'))
        return {};
    while (path.size() > 1 && path.endsWith('/'))
        path.chop(1);
    const int slash = path.lastIndexOf('/');
    const QByteArray last = path.mid(slash + 1);
    const bool whole = last.isEmpty() || last == "." || last == "..";
    const QByteArray folder = whole ? path : slash < 0 ? QByteArray(".") : slash == 0 ? QByteArray("/") : path.left(slash);
    char *real = realpath(folder.constData(), nullptr);
    if (!real)
        return {};
    QByteArray resolved(real);
    free(real);
    if (whole)
        return resolved;
    return resolved == "/" ? "/" + last : resolved + "/" + last;
}

bool Scanner::isInside(const QByteArray &path, const QByteArray &folder) {
    return folder == "/" ? path.size() > 1 : path.startsWith(folder + "/");
}

Reason Scanner::blockedPath(const QByteArray &path) const {
    if (path == m_home)
        return Reason::HomeFolder;
    // The folders themselves; what users keep inside them is theirs.
    for (const char *folder : {"/", "/home", "/tmp", "/mnt", "/media", "/opt", "/srv", "/var/tmp", "/run/media", "/run/user"})
        if (path == folder)
            return Reason::SystemFolder;
    if (isInside(m_home, path))
        return Reason::HoldsHomeFolder;
    for (const char *mine : {"/var/tmp", "/run/media", "/run/user"})
        if (isInside(path, mine))
            return Reason::None;
    for (const char *folder : {"/usr", "/etc", "/boot", "/efi", "/bin", "/sbin", "/lib", "/lib64", "/proc", "/sys", "/dev",
                               "/root", "/run", "/var", "/nix", "/lost+found"})
        if (path == folder || isInside(path, folder))
            return path.startsWith("/dev/") ? Reason::SpecialFile : Reason::SystemFolder;
    return Reason::None;
}

ScanItem Scanner::scan(const QByteArray &given, const std::atomic_bool *cancel) const {
    ScanItem item;
    item.path = itemPath(given);
    auto refuse = [&](Reason reason) {
        item.verdict = {Level::Blocked, reason, false};
        return item;
    };
    if (item.path.isEmpty()) {
        item.path = given;
        return refuse(Reason::NotFound);
    }
    struct statx info {};
    if (!statOf(AT_FDCWD, item.path.constData(), &info))
        return refuse(errno == EACCES ? Reason::NoPermission : Reason::NotFound);
    if (const Reason reason = blockedPath(item.path); reason != Reason::None)
        return refuse(reason);
    // The home folder reached under another name, such as a bind mount.
    struct statx home {};
    if (S_ISDIR(info.stx_mode) && statOf(AT_FDCWD, m_home.constData(), &home) && home.stx_ino == info.stx_ino
        && home.stx_dev_major == info.stx_dev_major && home.stx_dev_minor == info.stx_dev_minor)
        return refuse(Reason::HomeFolder);
    if (info.stx_attributes & (STATX_ATTR_MOUNT_ROOT | STATX_ATTR_AUTOMOUNT))
        return refuse(Reason::MountedDrive);

    item.drive = m_drives(info.stx_mnt_id);
    if (item.drive.readOnly)
        return refuse(Reason::ReadOnlyDrive);

    const int slash = item.path.lastIndexOf('/');
    const QByteArray folderPath = slash == 0 ? QByteArray("/") : item.path.left(slash);
    const Fd folder(open(folderPath.constData(), O_PATH | O_DIRECTORY | O_CLOEXEC));
    struct statx parent {};
    if (!folder.valid() || !statOf(folder.get(), nullptr, &parent))
        return refuse(Reason::NoPermission);

    Walk walk{item, cancel, verdictFor(item.drive), {}, false};

    item.root.name = item.path.mid(slash + 1);
    item.root.mountId = info.stx_mnt_id;
    item.verdict = {Level::Wiped, Reason::None, false};
    const bool writable = faccessat(folder.get(), ".", W_OK | X_OK, AT_EACCESS) == 0;
    const bool sticky = (parent.stx_mode & S_ISVTX) && parent.stx_uid != geteuid() && info.stx_uid != geteuid();
    visit(walk, folder.get(), item.root, item.path, writable && !sticky, 0);

    if (item.root.skip != Reason::None)
        return refuse(item.root.skip);
    if (item.root.type == Node::Type::Link)
        item.verdict = {Level::Deleted, Reason::LinkOnly, false};
    else if (!walk.anyContents)
        item.verdict = walk.base;

    for (const Walk::Names &names : std::as_const(walk.linked))
        item.namesElsewhere += names.all > names.inside ? names.all - names.inside : 0;

    if (!(cancel && *cancel)) {
        if (!m_openRead)
            m_open = openFiles();
        m_openRead = true;
        for (auto it = m_open.cbegin(); it != m_open.cend(); ++it)
            if ((it.key() == item.path || isInside(it.key(), item.path)) && !item.openIn.contains(it.value()))
                item.openIn << it.value();
        item.openIn.sort();
    }
    return item;
}

void Scanner::visit(Walk &walk, int folder, Node &node, const QByteArray &path, bool folderWritable, int depth) const {
    if (walk.cancel && *walk.cancel)
        return;
    struct statx info {};
    if (!statOf(folder, node.name.constData(), &info))
        return walk.skip(node, path, errno == EACCES ? Reason::NoPermission : Reason::NotFound);

    const mode_t kind = info.stx_mode & S_IFMT;
    node.type = kind == S_IFREG ? Node::Type::File
                : kind == S_IFDIR ? Node::Type::Folder
                : kind == S_IFLNK ? Node::Type::Link
                                  : Node::Type::Special;
    node.deviceMajor = info.stx_dev_major;
    node.deviceMinor = info.stx_dev_minor;
    node.inode = info.stx_ino;
    node.birth = info.stx_mask & STATX_BTIME ? nanoseconds(info.stx_btime) : 0;
    node.modified = nanoseconds(info.stx_mtime);
    node.size = node.type == Node::Type::File ? qint64(info.stx_size) : 0;
    node.names = info.stx_nlink;
    node.hidden = node.name.startsWith('.');

    // Another mounted drive inside the folder is somebody else's contents,
    // whether it is a disk, a bind mount or a single mounted file.
    if (info.stx_mnt_id != walk.item.root.mountId || (info.stx_attributes & (STATX_ATTR_MOUNT_ROOT | STATX_ATTR_AUTOMOUNT)))
        return walk.skip(node, path, Reason::MountedDrive);
    node.mountId = info.stx_mnt_id;
    // Every btrfs subvolume's top folder is inode 256: a snapshot, or a
    // volume the user made on purpose.
    if (node.type == Node::Type::Folder && walk.item.drive.fsType == "btrfs" && node.inode == 256)
        return walk.skip(node, path, Reason::Subvolume);
    if (node.type == Node::Type::Special)
        return walk.skip(node, path, Reason::SpecialFile);
    if (info.stx_attributes & (STATX_ATTR_IMMUTABLE | STATX_ATTR_APPEND))
        return walk.skip(node, path, Reason::Locked);
    if (!folderWritable)
        return walk.skip(node, path, Reason::NoPermission);

    const bool mine = info.stx_uid == geteuid();
    if (node.type == Node::Type::Link) {
        ++walk.item.files;
        ++walk.item.links;
    } else {
        // O_NONBLOCK, since a pipe may have taken the name a moment ago.
        const Fd fd(openat(folder, node.name.constData(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_NOCTTY | O_CLOEXEC));
        const DosFlags flags = fd.valid() ? readDosFlags(fd.get()) : DosFlags();
        node.hidden |= flags.hidden;
        const int needed = node.type == Node::Type::File ? R_OK | W_OK : R_OK | W_OK | X_OK;
        const bool allowed = faccessat(folder, node.name.constData(), needed, AT_EACCESS | AT_SYMLINK_NOFOLLOW) == 0;
        node.readOnly = flags.readOnly || (!allowed && mine);

        if (node.type == Node::Type::File) {
            if (!allowed && !node.readOnly)
                return walk.skip(node, path, Reason::NoPermission);
            Layout layout;
            const bool ask = walk.base.overwrite || walk.base.reason == Reason::CopyOnWriteTrimmed;
            if (ask && fd.valid())
                readLayout(fd.get(), node.size, false, &layout);
            node.verdict = verdictFor(walk.item.drive, layout.traits);
            if (node.verdict.overwrite) {
                for (const Range &range : std::as_const(layout.ranges))
                    node.work += range.end - range.start;
                if (!fd.valid())
                    node.work = node.size;
            }
            walk.item.work += node.work;
            walk.item.bytes += node.size;
            ++walk.item.files;
            if (node.names > 1) {
                Walk::Names &names = walk.linked[node.inode];
                names.all = node.names;
                ++names.inside;
            }
            if (!walk.anyContents || node.verdict.level < walk.item.verdict.level)
                walk.item.verdict = node.verdict;
            walk.anyContents = true;
        } else {
            if (depth >= MAXIMUM_DEPTH)
                return walk.skip(node, path, Reason::TooDeep);
            const Fd list(fd.valid() ? openat(fd.get(), ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC) : -1);
            DIR *entries = list.valid() ? fdopendir(dup(list.get())) : nullptr;
            if (!entries)
                return walk.skip(node, path, Reason::Unreadable);
            while (const dirent *entry = readdir(entries)) {
                const QByteArray name(entry->d_name);
                if (name == "." || name == "..")
                    continue;
                Node child;
                child.name = name;
                node.children.push_back(std::move(child));
            }
            closedir(entries);
            std::sort(node.children.begin(), node.children.end(),
                      [](const Node &a, const Node &b) { return a.name < b.name; });
            // Someone else's folder that can't be changed keeps what is in it.
            // The user's own read-only one can be unlocked, if they say so.
            const bool writable = allowed || node.readOnly;
            const bool sticky = (info.stx_mode & S_ISVTX) && !mine;
            for (Node &child : node.children) {
                bool childWritable = writable;
                if (sticky) {
                    struct statx own {};
                    childWritable = writable && statOf(fd.get(), child.name.constData(), &own) && own.stx_uid == geteuid();
                }
                visit(walk, fd.get(), child, path + "/" + child.name, childWritable, depth + 1);
                if (walk.cancel && *walk.cancel)
                    return;
            }
            ++walk.item.folders;
        }
        if (node.readOnly)
            ++walk.item.readOnly;
    }
    if (node.hidden) {
        ++walk.item.hidden;
        if (walk.item.hiddenPaths.size() < ScanItem::shown)
            walk.item.hiddenPaths << path;
    }
}
