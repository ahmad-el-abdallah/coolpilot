#include "trash.h"

#include <QDateTime>
#include <QSet>
#include <QTimeZone>
#include <QUrl>

#include <algorithm>
#include <cerrno>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

constexpr qint64 maximumRecord = 8192;

struct Place {
    QByteArray files, info, where;
    bool windows = false;
    QByteArray top; // what a relative Path= is relative to; empty for the home trash
};

bool folderOf(const QByteArray &path, uid_t uid, bool needOwner, bool sticky = false) {
    struct stat info {};
    if (lstat(path.constData(), &info) != 0 || !S_ISDIR(info.st_mode))
        return false;
    if (needOwner && info.st_uid != uid)
        return false;
    return !sticky || (info.st_mode & S_ISVTX);
}

QByteArray baseName(const QByteArray &path) { return path.mid(path.lastIndexOf('/') + 1); }
QByteArray folderName(const QByteArray &path) {
    const int slash = path.lastIndexOf('/');
    return slash <= 0 ? QByteArray("/") : path.left(slash);
}

// A small file read without following a link, whole or not at all.
QByteArray record(int folder, const QByteArray &name) {
    const int fd = openat(folder, name.constData(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0)
        return {};
    struct stat info {};
    QByteArray data;
    if (fstat(fd, &info) == 0 && S_ISREG(info.st_mode) && info.st_size <= maximumRecord) {
        data.resize(int(info.st_size));
        const ssize_t got = read(fd, data.data(), size_t(data.size()));
        data.resize(got < 0 ? 0 : int(got));
    }
    close(fd);
    return data;
}

void readInfo(const QByteArray &data, const Place &place, TrashItem &item) {
    for (const QByteArray &line : data.split('\n')) {
        if (line.startsWith("Path=")) {
            QByteArray path = QByteArray::fromPercentEncoding(line.mid(5).trimmed());
            if (!path.startsWith('/') && !place.top.isEmpty())
                path = place.top + (place.top.endsWith('/') ? "" : "/") + path;
            item.origin = QString::fromUtf8(path);
        } else if (line.startsWith("DeletionDate=")) {
            item.deleted = QString::fromUtf8(line.mid(13).trimmed());
        }
    }
}

// Windows' $I file: version, size, deletion time, then the old path in UTF-16.
void readRecycle(const QByteArray &data, TrashItem &item) {
    auto number = [&](int at, int bytes) {
        quint64 value = 0;
        for (int i = bytes - 1; i >= 0; --i)
            value = (value << 8) | quint8(data.at(at + i));
        return value;
    };
    if (data.size() < 28)
        return;
    const quint64 version = number(0, 8);
    int start = 0, chars = 0;
    if (version == 2) {
        start = 28;
        chars = int(number(24, 4));
    } else if (version == 1) {
        start = 24;
        chars = 260;
    } else {
        return;
    }
    QString path;
    for (int i = 0; i < chars && start + 2 * i + 1 < data.size(); ++i) {
        const char16_t unit = char16_t(number(start + 2 * i, 2));
        if (unit == 0)
            break;
        path += QChar(unit);
    }
    item.origin = path.replace('\\', '/');
    const quint64 stamp = number(16, 8); // 100 ns since 1601
    if (stamp)
        item.deleted = QDateTime::fromSecsSinceEpoch(qint64(stamp / 10000000ULL) - 11644473600LL, QTimeZone::UTC).toString(Qt::ISODate);
}

void list(const Place &place, TrashListing &out, int limit) {
    DIR *files = opendir(place.files.constData());
    if (!files)
        return;
    const int infoFolder = open(place.info.constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    while (const dirent *entry = readdir(files)) {
        const QByteArray name = entry->d_name;
        if (name == "." || name == "..")
            continue;
        QByteArray infoName;
        if (place.windows) {
            // $R holds the contents and $I what Windows remembers about them.
            if (!name.startsWith("$R"))
                continue;
            infoName = "$I" + name.mid(2);
        } else {
            infoName = name + ".trashinfo";
        }
        if (out.items.size() >= limit) {
            out.truncated = true;
            break;
        }
        struct stat info {};
        if (fstatat(dirfd(files), name.constData(), &info, AT_SYMLINK_NOFOLLOW) != 0)
            continue;
        TrashItem item;
        item.path = place.files + "/" + name;
        item.name = QString::fromUtf8(name);
        item.where = QString::fromUtf8(place.where);
        item.kind = place.windows ? "windows" : "freedesktop";
        item.type = S_ISREG(info.st_mode) ? "file" : S_ISDIR(info.st_mode) ? "folder" : S_ISLNK(info.st_mode) ? "link" : "special";
        item.bytes = S_ISREG(info.st_mode) ? qint64(info.st_size) : 0;
        if (infoFolder >= 0) {
            const QByteArray data = record(infoFolder, infoName);
            if (!data.isEmpty()) {
                item.infoPath = place.info + "/" + infoName;
                if (place.windows)
                    readRecycle(data, item);
                else
                    readInfo(data, place, item);
            }
        }
        out.items.append(item);
    }
    if (infoFolder >= 0)
        close(infoFolder);
    closedir(files);
}

} // namespace

TrashListing findTrash(const QByteArray &homeTrash, const QByteArrayList &tops, uid_t uid, int limit) {
    QVector<Place> places;
    if (!homeTrash.isEmpty() && folderOf(homeTrash, uid, true))
        places.append({homeTrash + "/files", homeTrash + "/info", "home", false, {}});
    QSet<QPair<quint64, quint64>> seen;
    const QByteArray me = QByteArray::number(qulonglong(uid));
    for (const QByteArray &top : tops) {
        const QByteArray prefix = top == "/" ? QByteArray() : top;
        const QByteArray own = prefix + "/.Trash-" + me;
        if (folderOf(own, uid, true))
            places.append({own + "/files", own + "/info", top, false, top});
        const QByteArray shared = prefix + "/.Trash";
        if (folderOf(shared, uid, false, true) && folderOf(shared + "/" + me, uid, true))
            places.append({shared + "/" + me + "/files", shared + "/" + me + "/info", top, false, top});
        for (const char *name : {"$RECYCLE.BIN", "$Recycle.Bin"}) {
            const QByteArray bin = prefix + "/" + name;
            struct stat info {};
            if (lstat(bin.constData(), &info) != 0 || !S_ISDIR(info.st_mode)
                || seen.contains({quint64(info.st_dev), quint64(info.st_ino)}))
                continue;
            seen.insert({quint64(info.st_dev), quint64(info.st_ino)});
            DIR *sids = opendir(bin.constData());
            if (!sids)
                continue;
            while (const dirent *entry = readdir(sids)) {
                const QByteArray sid = entry->d_name;
                if (sid == "." || sid == ".." || !sid.startsWith("S-"))
                    continue;
                const QByteArray folder = bin + "/" + sid;
                // Files straight inside the SID folder, as Windows keeps them.
                if (folderOf(folder, uid, false) && access(folder.constData(), R_OK | W_OK | X_OK) == 0)
                    places.append({folder, folder, top + " (" + sid + ")", true, top});
            }
            closedir(sids);
        }
    }
    TrashListing out;
    for (const Place &place : std::as_const(places))
        list(place, out, limit);
    std::stable_sort(out.items.begin(), out.items.end(), [](const TrashItem &a, const TrashItem &b) { return a.deleted > b.deleted; });
    return out;
}

namespace {

// The trash folder a path is in, when it is one of the user's.
bool ownTrash(const QByteArray &folder, const QByteArray &homeTrash, uid_t uid, bool *windows) {
    const QByteArray me = QByteArray::number(qulonglong(uid));
    *windows = false;
    if (!homeTrash.isEmpty() && folder == homeTrash)
        return true;
    if (baseName(folder) == ".Trash-" + me)
        return true;
    if (baseName(folder) == me && baseName(folderName(folder)) == ".Trash")
        return true;
    if (baseName(folder).startsWith("S-") && baseName(folderName(folder)).toUpper() == "$RECYCLE.BIN") {
        *windows = true;
        return true;
    }
    return false;
}

} // namespace

QByteArray trashInfoFor(const QByteArray &path, const QByteArray &homeTrash, uid_t uid) {
    const QByteArray name = baseName(path), parent = folderName(path);
    bool windows = false;
    if (name.isEmpty() || parent == "/")
        return {};
    if (baseName(parent) == "files" && ownTrash(folderName(parent), homeTrash, uid, &windows) && !windows)
        return folderName(parent) + "/info/" + name + ".trashinfo";
    if (name.startsWith("$R") && ownTrash(parent, homeTrash, uid, &windows) && windows)
        return parent + "/$I" + name.mid(2);
    return {};
}

bool isTrashFolder(const QByteArray &path, const QByteArray &homeTrash, uid_t uid) {
    bool windows = false;
    const QByteArray name = baseName(path);
    if (ownTrash(path, homeTrash, uid, &windows))
        return true;
    if ((name == "files" || name == "info") && ownTrash(folderName(path), homeTrash, uid, &windows) && !windows)
        return true;
    // The folders that hold every user's trash, or every Windows account's.
    return name == ".Trash" || name.toUpper() == "$RECYCLE.BIN";
}
