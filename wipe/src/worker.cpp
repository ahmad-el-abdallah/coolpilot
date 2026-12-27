#include "worker.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QMutexLocker>
#include <QSet>
#include <QThreadPool>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <csignal>
#include <cstring>
#include <thread>
#include <iostream>
#include <memory>
#include <string>
#include <sys/statvfs.h>
#include <unistd.h>

#include "deletedscan.h"
#include "driveinfo.h"
#include "freespace.h"
#include "inhibitor.h"
#include "scanner.h"
#include "trash.h"
#include "wiper.h"

namespace {

QString text(const QByteArray &bytes) {
    return QString::fromUtf8(bytes);
}

QString mediaId(Media media) {
    switch (media) {
    case Media::Hdd: return "hdd";
    case Media::Ssd: return "ssd";
    case Media::Flash: return "flash";
    case Media::Memory: return "memory";
    case Media::Unknown: break;
    }
    return "unknown";
}

QString typeId(Node::Type type) {
    switch (type) {
    case Node::Type::File: return "file";
    case Node::Type::Folder: return "folder";
    case Node::Type::Link: return "link";
    case Node::Type::Special: break;
    }
    return "special";
}

QJsonObject driveJson(const DriveInfo &drive) {
    return {{"mountPoint", text(drive.mountPoint)}, {"filesystem", drive.fsType},      {"media", mediaId(drive.media)},
            {"usb", drive.usb},                      {"encrypted", drive.encrypted}, {"trim", drive.canTrim}};
}

// Where inside the item a path is, so no line begins with the whole path again.
QString inside(const QByteArray &item, const QByteArray &path) {
    return path == item ? QString() : text(path.mid(item.size() + 1));
}

QJsonObject itemJson(int id, const ScanItem &item) {
    QJsonObject object{{"id", id},
                       {"path", text(item.path)},
                       {"verdict", Texts::levelId(item.verdict.level)},
                       {"label", Texts::level(item.verdict.level)},
                       {"reason", Texts::reasonId(item.verdict.reason)},
                       {"detail", Texts::reason(item.verdict.reason)},
                       {"blocked", item.blocked()}};
    if (!item.drive.mountPoint.isEmpty())
        object["drive"] = driveJson(item.drive);
    if (item.blocked())
        return object;
    QJsonArray kept, hidden;
    for (int i = 0; i < item.skippedPaths.size() && i < 5; ++i)
        kept << QJsonObject{{"path", inside(item.path, item.skippedPaths[i].first)},
                            {"detail", Texts::reason(item.skippedPaths[i].second)}};
    for (const QByteArray &path : item.hiddenPaths)
        if (path != item.path)
            hidden << inside(item.path, path);
    object["type"] = typeId(item.root.type);
    object["bytes"] = item.bytes;
    object["files"] = item.files;
    object["folders"] = item.folders;
    object["hidden"] = item.hidden;
    object["hiddenPaths"] = hidden;
    object["links"] = item.links;
    object["readOnly"] = item.readOnly;
    object["otherNames"] = item.namesElsewhere;
    // Whether those other names keep the contents, as on a drive that can't overwrite.
    object["otherNamesKeepContents"] = item.drive.kind == FsKind::Network || item.drive.kind == FsKind::Unknown;
    object["openIn"] = QJsonArray::fromStringList(item.openIn);
    object["keptCount"] = item.skipped;
    object["kept"] = kept;
    return object;
}

QString stateId(Problem::State state) {
    switch (state) {
    case Problem::State::Untouched: return "untouched";
    case Problem::State::PartlyOverwritten: return "partly";
    case Problem::State::Emptied: return "emptied";
    }
    return "untouched";
}

QJsonObject resultJson(int id, const ItemResult &result) {
    QJsonArray problems;
    for (const Problem &problem : result.problems)
        problems << QJsonObject{{"path", inside(result.path, problem.path)},
                                {"state", stateId(problem.state)},
                                {"detail", Texts::reason(problem.reason, problem.error)}};
    return {{"id", id},
            {"level", Texts::levelId(result.level)},
            {"removed", result.removed},
            {"expected", result.expected},
            {"complete", result.complete},
            {"stopped", result.stopped},
            {"problems", problems},
            {"problemCount", result.problemCount},
            {"partly", result.count(Problem::State::PartlyOverwritten)},
            {"emptied", result.count(Problem::State::Emptied)}};
}

// Whether btrfs is nearly out of room for its own records, which are kept
// apart from the contents and can run out first.
bool btrfsMetadataLow(const QByteArray &source) {
    const QString device = QFileInfo(QFile::decodeName(source)).canonicalFilePath();
    const QString name = QFileInfo(device).fileName();
    for (const QFileInfo &filesystem : QDir("/sys/fs/btrfs").entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        if (!QFileInfo::exists(filesystem.filePath() + "/devices/" + name))
            continue;
        auto number = [&](const QString &file) {
            QFile in(filesystem.filePath() + "/allocation/metadata/" + file);
            return in.open(QIODevice::ReadOnly) ? in.readAll().trimmed().toLongLong() : -1LL;
        };
        const qint64 total = number("total_bytes"), used = number("bytes_used");
        return total >= 0 && used >= 0 && total - used < (32 << 20);
    }
    return false;
}

struct DriveEntry {
    QByteArray folder; // one on it that the user can write in
    DriveInfo drive;
    qint64 total = 0;
    qint64 free = 0;
    bool system = false; // the one the desktop runs from, which keeps a reserve
};

QVector<DriveEntry> realDrives() {
    const DriveProbe probe;
    const QByteArray home = QFile::encodeName(QDir::homePath());
    const DriveInfo main = probe.driveFor("/"), mine = probe.driveFor(home);
    QVector<DriveEntry> entries;
    QSet<QByteArray> seen;
    for (const DriveInfo &drive : probe.all()) {
        if ((drive.kind != FsKind::InPlace && drive.kind != FsKind::CopyOnWrite) || drive.readOnly
            || !drive.source.startsWith("/dev/") || seen.contains(drive.source))
            continue;
        // Free space belongs to a filesystem, however many places it is mounted at, so
        // the first folder of it the user can write in does for all of them.
        QByteArray folder;
        if (access(drive.mountPoint.constData(), W_OK | X_OK) == 0)
            folder = drive.mountPoint;
        else if (mine.mountId == drive.mountId && access(home.constData(), W_OK | X_OK) == 0)
            folder = home;
        if (folder.isEmpty())
            continue;
        struct statvfs volume {};
        if (statvfs(folder.constData(), &volume) != 0)
            continue;
        seen.insert(drive.source);
        DriveEntry entry;
        entry.folder = folder;
        entry.drive = drive;
        entry.total = qint64(volume.f_blocks) * qint64(volume.f_frsize);
        entry.free = qint64(volume.f_bavail) * qint64(volume.f_frsize);
        entry.system = drive.source == main.source || drive.source == mine.source;
        entries << entry;
    }
    // What the desktop runs from comes last: it is the one that needs care.
    std::stable_sort(entries.begin(), entries.end(), [](const DriveEntry &a, const DriveEntry &b) { return !a.system && b.system; });
    return entries;
}

// The user's own trash, resolved so that paths can be compared with it. Empty when there is none.
QByteArray homeTrashPath() {
    const QByteArray data = qgetenv("XDG_DATA_HOME");
    const QByteArray base = data.startsWith('/') ? data : QFile::encodeName(QDir::homePath()) + "/.local/share";
    QByteArray found;
    if (char *real = realpath((base + "/Trash").constData(), nullptr)) {
        found = real;
        free(real);
    }
    return found;
}

// Where the user's files could have been trashed, apart from the home folder:
// the local drives only, since a dead network drive would hold every command up.
QByteArrayList trashTops() {
    QByteArrayList tops;
    // Tests name the drives to look in (colon-separated, empty for none), so that they never read
    // the real ones. CoolPilot's service starts the helper with a fixed environment and never sets this.
    if (qEnvironmentVariableIsSet("COOLPILOT_WIPE_TRASH_TOPS")) {
        for (const QByteArray &top : qgetenv("COOLPILOT_WIPE_TRASH_TOPS").split(':'))
            if (top.startsWith('/'))
                tops << top;
        return tops;
    }
    for (const DriveInfo &drive : DriveProbe().all())
        if ((drive.kind == FsKind::InPlace || drive.kind == FsKind::CopyOnWrite) && !drive.readOnly
            && drive.source.startsWith("/dev/") && !tops.contains(drive.mountPoint))
            tops << drive.mountPoint;
    return tops;
}

QJsonObject trashJson(const TrashItem &item) {
    return {{"path", text(item.path)},   {"name", item.name},   {"origin", item.origin}, {"deleted", item.deleted},
            {"where", item.where},       {"kind", item.kind},   {"type", item.type},     {"bytes", item.bytes}};
}

// Set by SIGTERM or SIGINT, as when the service restarts. A watcher thread acts on it,
// since a signal handler can't take locks.
std::atomic_bool terminated{false};
extern "C" void onTerminate(int) {
    terminated = true;
}

class Worker {
public:
    Worker() {
        m_scans.setMaxThreadCount(1);
        m_jobs.setMaxThreadCount(1);
        m_finds.setMaxThreadCount(1);
    }

    int run() {
        {
            QJsonObject hello{{"event", "hello"}, {"version", 1}, {"home", QDir::homePath()}, {"systemReserve", systemReserve}};
            emitEvent(hello);
        }
        signal(SIGTERM, onTerminate);
        signal(SIGINT, onTerminate);
        std::thread([this] {
            while (!terminated)
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            // Whatever runs stops at the next safe place and cleans up first.
            stop();
            *m_cancel = true;
            m_scans.waitForDone();
            m_jobs.waitForDone();
            m_finds.waitForDone();
            _exit(0);
        }).detach();
        std::string line;
        while (std::getline(std::cin, line)) {
            if (line.empty())
                continue;
            QJsonParseError error;
            const QJsonObject command = QJsonDocument::fromJson(QByteArray::fromStdString(line), &error).object();
            if (error.error != QJsonParseError::NoError || command.isEmpty()) {
                emitEvent({{"event", "error"}, {"message", "bad command"}});
                continue;
            }
            handle(command);
        }
        // The page's side is gone: stop whatever runs, cleaning up first.
        stop();
        *m_cancel = true;
        m_scans.waitForDone();
        m_jobs.waitForDone();
        m_finds.waitForDone();
        return 0;
    }

private:
    struct Entry {
        int id = 0;
        QByteArray path;
        bool scanning = true;
        ScanItem scan;
        // The trash record that goes with a trashed item, reviewed like the item.
        bool hasRecord = false;
        ScanItem record;
    };

    void emitEvent(QJsonObject event) {
        const QByteArray line = QJsonDocument(event).toJson(QJsonDocument::Compact) + '\n';
        QMutexLocker locker(&m_out);
        fwrite(line.constData(), 1, size_t(line.size()), stdout);
        fflush(stdout);
    }

    void fail(const QString &message, const QJsonObject &command = {}) {
        emitEvent({{"event", "error"}, {"message", message}, {"req", command["req"]}});
    }

    void handle(const QJsonObject &command) {
        const QString name = command["cmd"].toString();
        if (name == "stop") {
            stop();
        } else if (name == "add") {
            QByteArrayList paths;
            for (const QJsonValue &path : command["paths"].toArray())
                paths << path.toString().toUtf8();
            add(paths);
        } else if (name == "remove") {
            remove(command["id"].toInt());
        } else if (name == "clear") {
            clear();
        } else if (name == "wipe") {
            wipe(command["clearReadOnly"].toBool());
        } else if (name == "drives") {
            drives(command);
        } else if (name == "space") {
            space(command["folder"].toString().toUtf8());
        } else if (name == "leftovers") {
            leftovers(command);
        } else if (name == "removeLeftovers") {
            removeLeftovers(command);
        } else if (name == "browse") {
            browse(command);
        } else if (name == "find") {
            find(command);
        } else if (name == "trash") {
            trash(command);
        } else {
            fail("unknown command", command);
        }
    }

    bool working() const { return m_working; }

    // The list

    void add(const QByteArrayList &paths) {
        if (working() || paths.isEmpty())
            return fail("busy");
        // Adding to a finished list starts a new one.
        if (m_done)
            clear();
        const auto scanner = std::make_shared<Scanner>();
        for (const QByteArray &given : paths) {
            QByteArray path = Scanner::itemPath(given);
            if (path.isEmpty())
                path = given;
            if (!path.startsWith('/')) {
                emitEvent({{"event", "notice"}, {"kind", "not-absolute"}, {"path", text(given)}});
                continue;
            }
            addOne(path, scanner);
        }
    }

    void addOne(const QByteArray &path, const std::shared_ptr<Scanner> &scanner) {
        // A trash folder as a whole would leave the records of what was in it behind.
        if (isTrashFolder(path, homeTrash(), getuid())) {
            emitEvent({{"event", "notice"}, {"kind", "trash-folder"}, {"path", text(path.mid(path.lastIndexOf('/') + 1))}});
            return;
        }
        const QByteArray recordPath = trashInfoFor(path, homeTrash(), getuid());
        QVector<int> gone;
        int id = 0;
        {
            QMutexLocker locker(&m_list);
            // A folder already covers what is inside it, so nothing is listed twice.
            for (int i = int(m_entries.size()) - 1; i >= 0; --i) {
                const Entry &entry = m_entries[i];
                const bool known = !entry.scanning;
                const bool blocked = known && entry.scan.blocked();
                const bool covers = entry.path == path || (Scanner::isInside(path, entry.path) && !blocked);
                if (blocked && entry.path != path)
                    continue;
                if (covers) {
                    locker.unlock();
                    emitEvent({{"event", "notice"}, {"kind", "already-listed"}, {"path", text(path.mid(path.lastIndexOf('/') + 1))}});
                    return;
                }
                if (Scanner::isInside(entry.path, path) && scanner->blockedPath(path) == Reason::None) {
                    gone << entry.id;
                    m_entries.erase(m_entries.begin() + i);
                }
            }
            id = ++m_nextId;
            Entry entry;
            entry.id = id;
            entry.path = path;
            m_entries.push_back(entry);
            ++m_scanning;
        }
        for (const int removed : gone)
            emitEvent({{"event", "removed"}, {"id", removed}});
        emitEvent({{"event", "added"}, {"id", id}, {"path", text(path)}});
        m_scans.start([this, id, path, recordPath, scanner, cancel = m_cancel] {
            ScanItem item, record;
            bool hasRecord = false;
            if (!*cancel)
                item = scanner->scan(path, cancel.get());
            if (*cancel)
                return;
            if (!recordPath.isEmpty() && !item.blocked()) {
                record = scanner->scan(recordPath, cancel.get());
                // No record is nothing to keep consistent.
                hasRecord = !(record.blocked() && record.verdict.reason == Reason::NotFound);
            }
            if (*cancel)
                return;
            {
                QMutexLocker locker(&m_list);
                for (Entry &entry : m_entries)
                    if (entry.id == id) {
                        entry.scan = item;
                        entry.record = record;
                        entry.hasRecord = hasRecord;
                        entry.scanning = false;
                    }
                --m_scanning;
            }
            emitEvent({{"event", "scanned"}, {"id", id}, {"item", itemJson(id, item)}});
        });
    }

    void remove(int id) {
        if (working() || m_done)
            return fail("busy");
        {
            QMutexLocker locker(&m_list);
            const auto it = std::find_if(m_entries.begin(), m_entries.end(), [&](const Entry &e) { return e.id == id; });
            if (it == m_entries.end())
                return;
            // A scan still running finds no line to fill, and says nothing.
            if (it->scanning)
                --m_scanning;
            m_entries.erase(it);
        }
        emitEvent({{"event", "removed"}, {"id", id}});
    }

    void clear() {
        if (working())
            return fail("busy");
        *m_cancel = true;
        m_cancel = std::make_shared<std::atomic_bool>(false);
        {
            QMutexLocker locker(&m_list);
            m_entries.clear();
            m_scanning = 0;
        }
        m_done = false;
        emitEvent({{"event", "cleared"}});
    }

    // Wiping

    void wipe(bool clearReadOnly) {
        if (working())
            return fail("busy");
        QVector<ScanItem> items, records;
        QVector<int> ids;
        QVector<bool> hasRecord;
        {
            QMutexLocker locker(&m_list);
            if (m_scanning != 0 || m_done)
                return fail("not ready");
            bool any = false;
            for (const Entry &entry : m_entries) {
                items << entry.scan;
                records << entry.record;
                hasRecord << entry.hasRecord;
                ids << entry.id;
                any = any || !entry.scan.blocked();
            }
            if (!any)
                return fail("nothing to wipe");
        }
        WipeOptions options;
        options.clearReadOnly = clearReadOnly;
        auto wiper = std::make_shared<Wiper>(options);
        wiper->onProgress = [this](const WipeProgress &progress) { emitProgress("files", progress); };
        begin("files", wiper, nullptr);
        m_jobs.start([this, wiper, items, records, hasRecord, ids] {
            const QVector<ItemResult> results = wiper->run(items);
            // A trashed item's record says where it came from, so it goes with the item:
            // only when the item is gone, and only if it still is what was reviewed.
            QVector<ScanItem> goneRecords;
            QVector<int> which;
            for (int i = 0; i < results.size() && i < ids.size(); ++i)
                if (hasRecord[i] && results[i].complete && !records[i].blocked()) {
                    goneRecords << records[i];
                    which << i;
                }
            QVector<ItemResult> recordResults;
            if (!goneRecords.isEmpty())
                recordResults = Wiper().run(goneRecords);
            QJsonArray list;
            for (int i = 0; i < results.size() && i < ids.size(); ++i) {
                QJsonObject object = resultJson(ids[i], results[i]);
                const int at = int(which.indexOf(i));
                if (at >= 0 && at < recordResults.size())
                    object["recordLevel"] = Texts::levelId(recordResults[at].level);
                object["record"] = !hasRecord[i] ? "none"
                                   : at >= 0 && at < recordResults.size() && recordResults[at].complete ? "removed"
                                   : results[i].complete ? "failed" : "kept";
                list << object;
            }
            m_done = true;
            end();
            emitEvent({{"event", "wiped"}, {"results", list}});
            emitEvent({{"event", "state"}, {"state", "done"}, {"job", "files"}});
        });
    }

    void begin(const char *job, std::shared_ptr<Wiper> wiper, std::shared_ptr<FreeSpaceWiper> space) {
        {
            QMutexLocker locker(&m_list);
            m_wiper = std::move(wiper);
            m_space = std::move(space);
        }
        m_working = true;
        emitEvent({{"event", "state"}, {"state", "wiping"}, {"job", job}});
    }

    void end() {
        QMutexLocker locker(&m_list);
        m_wiper.reset();
        m_space.reset();
        m_working = false;
    }

    void stop() {
        QMutexLocker locker(&m_list);
        if (m_wiper)
            m_wiper->stop();
        if (m_space)
            m_space->stop();
    }

    void emitProgress(const char *job, const WipeProgress &progress) {
        emitEvent({{"event", "progress"},
                   {"job", job},
                   {"item", progress.item},
                   {"path", text(progress.path)},
                   {"bytesDone", progress.bytesDone},
                   {"bytesTotal", progress.bytesTotal},
                   {"filesDone", progress.filesDone},
                   {"filesTotal", progress.filesTotal}});
    }

    // Drives and free space

    void drives(const QJsonObject &command) {
        QJsonArray list;
        for (const DriveEntry &entry : realDrives()) {
            QJsonObject drive = driveJson(entry.drive);
            drive["folder"] = text(entry.folder);
            drive["total"] = entry.total;
            drive["free"] = entry.free;
            drive["system"] = entry.system;
            drive["reserve"] = entry.system ? systemReserve : 0;
            list << drive;
        }
        emitEvent({{"event", "drives"}, {"drives", list}, {"req", command["req"]}});
    }

    void space(const QByteArray &folder) {
        if (working())
            return fail("busy");
        // Only a drive that the list names, so a page can't point this at an arbitrary folder.
        const QVector<DriveEntry> entries = realDrives();
        const auto it = std::find_if(entries.begin(), entries.end(), [&](const DriveEntry &e) { return e.folder == folder; });
        if (it == entries.end())
            return fail("no such drive");
        const DriveEntry entry = *it;
        FreeSpaceOptions options;
        options.folder = entry.folder;
        options.reserve = entry.system ? systemReserve : 0;
        if (entry.drive.fsType == "btrfs")
            options.metadataLow = [source = entry.drive.source] { return btrfsMetadataLow(source); };
        auto wiper = std::make_shared<FreeSpaceWiper>(options);
        wiper->onProgress = [this](const WipeProgress &progress) { emitProgress("space", progress); };
        begin("space", nullptr, wiper);
        m_done = false;
        m_jobs.start([this, wiper, entry] {
            // The computer stays awake for as long as this runs.
            const SleepInhibitor inhibitor(QStringLiteral("Wiping free space"));
            const FreeSpaceResult r = wiper->run();
            static const char *ends[] = {"full", "reserve", "metadata-low", "stopped", "failed"};
            end();
            emitEvent({{"event", "spaceDone"},
                       {"drive", text(entry.drive.mountPoint)},
                       {"system", entry.system},
                       {"end", ends[int(r.end)]},
                       {"written", r.written},
                       {"freeAfter", r.freeAfter},
                       {"keptBySystem", r.keptBySystem},
                       {"unwritable", r.unwritable},
                       {"error", r.error ? Texts::reason(Reason::SystemError, r.error) : QString()},
                       {"cleaned", r.cleaned},
                       {"leftover", text(r.leftover)},
                       {"awake", inhibitor.active()},
                       {"reserve", entry.system ? systemReserve : 0}});
            emitEvent({{"event", "state"}, {"state", "idle"}, {"job", "space"}});
        });
    }

    // Interrupted wipes

    void leftovers(const QJsonObject &command) {
        // Only the top of each drive, where a wipe puts its folder.
        QByteArrayList folders;
        const DriveProbe probe;
        for (const DriveInfo &drive : probe.all())
            if ((drive.kind == FsKind::InPlace || drive.kind == FsKind::CopyOnWrite) && !drive.readOnly)
                folders << drive.mountPoint;
        folders << QFile::encodeName(QDir::homePath());
        m_found = ::findLeftovers(folders);
        sendLeftovers(command);
    }

    void sendLeftovers(const QJsonObject &command) {
        QJsonArray list;
        for (const Leftover &leftover : std::as_const(m_found))
            list << QJsonObject{{"path", text(leftover.path)}, {"bytes", leftover.bytes}, {"files", leftover.files}};
        emitEvent({{"event", "leftovers"}, {"items", list}, {"req", command["req"]}});
    }

    void removeLeftovers(const QJsonObject &command) {
        if (working())
            return fail("busy", command);
        // Only what the last search found, never a path from the page.
        QVector<Leftover> stayed;
        for (const Leftover &leftover : std::as_const(m_found))
            if (!removeLeftover(leftover.path))
                stayed << leftover;
        m_found = stayed;
        sendLeftovers(command);
    }

    // Deleted files that may still be there: a read-only look at a disk image or a drive the user can read

    void find(const QJsonObject &command) {
        if (m_finding)
            return fail("busy", command);
        const QByteArray image = command["path"].toString().toUtf8();
        m_finding = true;
        emitEvent({{"event", "finding"}, {"path", text(image)}});
        m_finds.start([this, image, cancel = m_cancel] {
            const DeletedScanResult result = scanDeleted(image, {}, cancel.get());
            m_finding = false;
            emitEvent({{"event", "found"}, {"path", text(image)}, {"result", toJson(result)}});
        });
    }

    // The trash folders

    // Looked for again until it is found: the folder is made when the first file is trashed, which may be after the helper started
    const QByteArray &homeTrash() {
        if (!m_homeTrashRead || m_homeTrash.isEmpty()) {
            m_homeTrash = homeTrashPath();
            m_homeTrashRead = true;
        }
        return m_homeTrash;
    }

    void trash(const QJsonObject &command) {
        const TrashListing found = findTrash(homeTrash(), trashTops(), getuid());
        QJsonArray list;
        for (const TrashItem &item : found.items)
            list << trashJson(item);
        emitEvent({{"event", "trash"}, {"items", list}, {"truncated", found.truncated}, {"req", command["req"]}});
    }

    // The file picker's folder listing

    void browse(const QJsonObject &command) {
        QString path = command["path"].toString();
        if (path.isEmpty())
            path = QDir::homePath();
        const QFileInfo folder(path);
        if (!folder.isAbsolute() || !folder.isDir()) {
            emitEvent({{"event", "browse"}, {"path", path}, {"error", "not a folder"}, {"req", command["req"]}});
            return;
        }
        const QString here = folder.canonicalFilePath();
        QList<QJsonObject> entries;
        const int limit = 5000;
        QDir dir(here);
        dir.setFilter(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System);
        const QFileInfoList list = dir.entryInfoList();
        for (const QFileInfo &info : list) {
            if (entries.size() >= limit)
                break;
            const bool link = info.isSymLink();
            entries.append(QJsonObject{{"name", info.fileName()},
                                   {"type", link ? "link" : info.isDir() ? "folder" : info.isFile() ? "file" : "special"},
                                   {"size", link || info.isDir() ? 0 : info.size()},
                                   {"hidden", info.fileName().startsWith('.')}});
        }
        std::stable_sort(entries.begin(), entries.end(), [](const QJsonObject &a, const QJsonObject &b) {
            const bool af = a["type"] == "folder", bf = b["type"] == "folder";
            if (af != bf)
                return af;
            return a["name"].toString().compare(b["name"].toString(), Qt::CaseInsensitive) < 0;
        });
        QJsonArray sorted;
        for (const QJsonObject &entry : std::as_const(entries))
            sorted << entry;
        emitEvent({{"event", "browse"},
                   {"path", here},
                   {"parent", here == "/" ? QString() : QFileInfo(here).dir().absolutePath()},
                   {"home", QDir::homePath()},
                   {"entries", sorted},
                   {"truncated", list.size() > limit},
                   {"req", command["req"]}});
    }

    QMutex m_out, m_list;
    QThreadPool m_scans, m_jobs, m_finds;
    std::atomic_bool m_finding{false};
    std::vector<Entry> m_entries;
    int m_nextId = 0;
    int m_scanning = 0;
    std::atomic_bool m_working{false};
    std::atomic_bool m_done{false};
    std::shared_ptr<std::atomic_bool> m_cancel = std::make_shared<std::atomic_bool>(false);
    std::shared_ptr<Wiper> m_wiper;
    std::shared_ptr<FreeSpaceWiper> m_space;
    QVector<Leftover> m_found;
    QByteArray m_homeTrash;
    bool m_homeTrashRead = false;
};

} // namespace

int runWorker() {
    Worker worker;
    return worker.run();
}
