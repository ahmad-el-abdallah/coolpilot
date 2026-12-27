#include "deletedscan.h"

#include "freespace.h"
#include "noise.h"

#include <QElapsedTimer>
#include <QJsonArray>
#include <QProcess>
#include <QRegularExpression>

#include <sys/stat.h>

namespace {

// Runs a tool and reads at most `limit` bytes of its output (0 for all of it), then stops it.
// Nothing is sent to it, and it is given no shell.
bool run(const QString &program, const QStringList &arguments, qint64 limit, int seconds, const std::atomic_bool *cancel,
         QByteArray *out, QString *error) {
    QProcess process;
    process.setProcessChannelMode(QProcess::SeparateChannels);
    process.start(program, arguments, QIODevice::ReadOnly);
    if (!process.waitForStarted(5000)) {
        *error = QObject::tr("%1 can't start. The scan needs The Sleuth Kit (the sleuthkit package).").arg(program);
        return false;
    }
    process.closeWriteChannel();
    QElapsedTimer timer;
    timer.start();
    while (process.state() != QProcess::NotRunning) {
        process.waitForReadyRead(100);
        out->append(process.readAllStandardOutput());
        if ((limit && out->size() >= limit) || (cancel && *cancel) || timer.elapsed() > seconds * 1000LL) {
            process.kill();
            process.waitForFinished(2000);
            break;
        }
    }
    out->append(process.readAllStandardOutput());
    if (limit)
        out->truncate(int(limit));
    if (!limit && process.exitStatus() == QProcess::NormalExit && process.exitCode() != 0) {
        *error = QString::fromUtf8(process.readAllStandardError()).trimmed().split('\n').value(0);
        if (error->isEmpty())
            *error = QObject::tr("%1 failed").arg(program);
        return false;
    }
    return true;
}

} // namespace

QString DeletedFile::stateId(State state) {
    switch (state) {
    case State::Recoverable: return "recoverable";
    case State::Partly: return "partly";
    case State::Wiped: return "wiped";
    case State::Unknown: return "unknown";
    case State::Unreadable: break;
    }
    return "unreadable";
}

DeletedScanResult scanDeleted(const QByteArray &image, const DeletedScanOptions &options, const std::atomic_bool *cancel) {
    DeletedScanResult result;
    // A path the user can read: a file or a drive. Never relative, so it can't read as an option.
    struct stat info {};
    if (!image.startsWith('/') || stat(image.constData(), &info) != 0 || !(S_ISREG(info.st_mode) || S_ISBLK(info.st_mode))) {
        result.error = QObject::tr("That isn't a disk image or a drive.");
        return result;
    }
    // -d: deleted names only; -r: into folders; -p: full paths; -m /: one line per file, with the size.
    QByteArray listing;
    if (!run(options.fls, {"-r", "-d", "-p", "-m", "/", QString::fromLocal8Bit(image)}, 0, options.timeoutSeconds, cancel, &listing,
             &result.error)) {
        if (result.error.contains("Cannot determine file system type") || result.error.contains("file system"))
            result.error += QObject::tr(". Scan a filesystem on its own, not a whole disk with partitions.");
        return result;
    }
    static const QRegularExpression inodeForm("^[0-9]+(-[0-9]+)*$");
    for (const QByteArray &line : listing.split('\n')) {
        // md5|name|inode|mode|uid|gid|size|atime|mtime|ctime|crtime
        const QList<QByteArray> fields = line.split('|');
        if (fields.size() < 11)
            continue;
        const QByteArray name = fields[1], inode = fields[2], mode = fields[3];
        const qint64 size = fields[6].toLongLong();
        // A file with contents (not a folder, not a name with nothing behind it), not the temporary
        // files of a wipe of free space, and not a reused entry.
        if (!mode.contains("/r") || size <= 0 || name.contains("realloc") || name.contains(leftoverPrefix) || !inodeForm.match(inode).hasMatch())
            continue;
        ++result.total;
        if (result.files.size() >= options.limit) {
            result.truncated = true;
            continue;
        }
        DeletedFile file;
        file.name = QString::fromUtf8(name);
        if (file.name.endsWith(" (deleted)"))
            file.name.chop(10);
        file.inode = inode;
        file.size = size;
        QByteArray head;
        QString ignored;
        if (cancel && *cancel)
            break;
        run(options.icat, {"-r", QString::fromLocal8Bit(image), QString::fromLatin1(inode)}, qMin(size, options.look), 60, cancel, &head,
            &ignored);
        // Tags sit at every 4 KiB of the file, so the blocks to look at are known.
        qint64 blocks = 0, tagged = 0;
        for (qint64 at = 0; at + WIPE_TAG_SIZE <= head.size(); at += WIPE_TAG_BLOCK) {
            ++blocks;
            if (hasWipeTag(head.constData() + at))
                ++tagged;
        }
        const bool anything = head.size() > 0 && head.count('\0') != head.size();
        if (!anything)
            file.state = DeletedFile::State::Unreadable;
        else if (head.size() < WIPE_TAG_SIZE)
            file.state = DeletedFile::State::Unknown; // too small to carry a tag, so a wipe can't be told apart
        else if (blocks && tagged == blocks)
            file.state = DeletedFile::State::Wiped;
        else if (tagged)
            file.state = DeletedFile::State::Partly;
        else
            file.state = DeletedFile::State::Recoverable;
        switch (file.state) {
        case DeletedFile::State::Recoverable: ++result.recoverable; break;
        case DeletedFile::State::Partly: ++result.partly; break;
        case DeletedFile::State::Wiped: ++result.wiped; break;
        case DeletedFile::State::Unreadable: ++result.unreadable; break;
        case DeletedFile::State::Unknown: ++result.unknown; break;
        }
        result.files.append(file);
    }
    return result;
}

QJsonObject toJson(const DeletedScanResult &result) {
    QJsonArray files;
    for (const DeletedFile &file : result.files)
        files << QJsonObject{{"name", file.name}, {"size", file.size}, {"state", DeletedFile::stateId(file.state)}};
    return {{"files", files},
            {"total", result.total},
            {"truncated", result.truncated},
            {"error", result.error},
            {"recoverable", result.recoverable},
            {"partly", result.partly},
            {"wiped", result.wiped},
            {"unreadable", result.unreadable},
            {"unknown", result.unknown}};
}
