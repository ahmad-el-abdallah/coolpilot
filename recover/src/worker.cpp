#include "worker.h"

#include "carver.h"
#include "catalog.h"
#include "copier.h"
#include "disks.h"
#include "drivefile.h"
#include "drives.h"
#include "inhibitor.h"
#include "restorer.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QProcess>
#include <QRegularExpression>
#include <QSocketNotifier>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QThread>
#include <QTimer>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <memory>
#include <sys/stat.h>
#include <unistd.h>

namespace {

struct Refusal {
    QString message;
};

struct Volume {
    qint64 from = 0, size = 0;
    QString kind;
    bool read = false;
};

// Locked parts look like noise: there is nothing to find in them.
bool locked(const Volume &v) { return v.kind == "luks" || v.kind == "bitlocker"; }

class Worker : public QObject {
public:
    Worker() {
        const QString runtime = qEnvironmentVariable("XDG_RUNTIME_DIR", "/run/user/" + QString::number(getuid()));
        const QString shown = runtime + "/coolpilot-recover";
        const QString cache =
            QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + "/coolpilot/recover";
        DriveFile::cleanUp(shown);
        for (const QString &old : QDir(cache).entryList(QDir::Dirs | QDir::NoDotAndDotDot))
            if (!QFileInfo::exists("/proc/" + old)) QDir(cache + '/' + old).removeRecursively();
        const QString mine = '/' + QString::number(getpid());
        m_shown = shown + mine;
        m_work = cache + mine;

        m_tell.setSingleShot(true);
        connect(&m_tell, &QTimer::timeout, this, [this] { tell(); });
        m_beat.setInterval(1000);
        connect(&m_beat, &QTimer::timeout, this, [this] { beat(); });
        connect(&m_scan, &QProcess::readyReadStandardOutput, this, [this] { readScan(); });
        connect(&m_scan, &QProcess::finished, this,
                [this](int code, QProcess::ExitStatus how) { scanEnded(code, how); });
        connect(&m_carver, &Carver::found, this, [this](const QVector<Entry> &entries) {
            for (const Entry &e : entries) m_catalog.addCarved(e);
            changed();
        });
        connect(&m_carver, &Carver::finished, this, [this](const QString &error) {
            if (!error.isEmpty()) note(error);
            nextVolume();
        });
        connect(&m_copier, &Copier::finished, this,
                [this](bool whole, const QString &error) { copyEnded(whole, error); });
        fcntl(STDIN_FILENO, F_SETFL, fcntl(STDIN_FILENO, F_GETFL) | O_NONBLOCK);
        connect(&m_input, &QSocketNotifier::activated, this, [this] { readInput(); });
        send(status());
    }

    ~Worker() override {
        // Everything that reads the drive has to be gone before it is closed.
        m_scan.disconnect(this);
        m_carver.disconnect(this);
        m_copier.disconnect(this);
        if (m_restorer) m_restorer->stop();
        if (m_thread) m_thread->wait();
        m_scan.kill();
        m_scan.waitForFinished(5000);
        m_carver.end();
        m_copier.end();
        closeDrive();
        QDir(m_work).removeRecursively();
    }

private:
    // ---- lines in and out
    void send(const QJsonObject &event) {
        const QByteArray line = QJsonDocument(event).toJson(QJsonDocument::Compact) + '\n';
        fwrite(line.constData(), 1, size_t(line.size()), stdout);
        fflush(stdout);
    }

    void readInput() {
        char buffer[65536];
        const ssize_t n = read(STDIN_FILENO, buffer, sizeof buffer);
        if (n < 0 && (errno == EAGAIN || errno == EINTR)) return;
        if (n <= 0) {
            m_input.setEnabled(false);
            QCoreApplication::quit();
            return;
        }
        m_buffer.append(buffer, n);
        for (qsizetype end; (end = m_buffer.indexOf('\n')) >= 0;) {
            const QJsonObject command = QJsonDocument::fromJson(m_buffer.left(end)).object();
            m_buffer.remove(0, end + 1);
            QJsonObject reply;
            try {
                reply = answer(command["cmd"].toString(), command);
                reply["ok"] = true;
            } catch (const Refusal &r) {
                reply = {{"error", r.message}};
            }
            if (m_entered) tell(); // whoever gets the answer has to know the new state already
            reply["event"] = "reply";
            reply["req"] = command["req"];
            send(reply);
        }
    }

    QJsonObject answer(const QString &name, const QJsonObject &c) {
        if (name == "drives") return listDrives();
        if (name == "results")
            return m_catalog.page(Catalog::Filter::fromJson(c), c["sort"].toString(), c["from"].toInt(),
                                  std::clamp(c["count"].toInt(100), 1, 500));
        if (name == "places") return places();
        if (name == "stop") {
            m_stopping = m_state != "idle" && m_state != "open";
            changed();
            halt();
            return {};
        }
        if (name == "close") {
            if (busy()) throw Refusal{"Stop what is running first"};
            closeDrive();
            changed();
            return {};
        }
        if (busy()) throw Refusal{"Something is still running. Stop it, or wait until it is done"};
        if (name == "open")
            open(c);
        else if (name == "copy")
            copy(c["folder"].toString());
        else if (name == "scan")
            scan(c["deep"].toBool());
        else if (name == "restore")
            restore(c);
        else
            throw Refusal{"Unknown command"};
        changed();
        return {};
    }

    // ---- what the page shows
    bool busy() const { return m_state != "idle" && m_state != "open"; }
    void changed() {
        if (!m_tell.isActive()) m_tell.start(500);
    }
    void tell() {
        m_tell.stop();
        m_entered = false;
        send(status());
    }
    void enter(const QString &state) {
        m_state = state;
        m_fraction = -1;
        if (busy()) {
            m_since.start();
            m_beat.start();
            // The password question can wait for hours; everything else should not be cut short by sleep.
            if (state != "opening" && !m_awake) m_awake = std::make_unique<SleepInhibitor>("Recovering files");
        } else {
            m_beat.stop();
            m_awake.reset();
            m_stopping = false;
        }
        m_entered = true;
        m_tell.start(0); // when whoever changed it has said the rest
    }
    void note(const QString &text) {
        if (!m_notes.contains(text) && m_notes.size() < 20) m_notes << text;
    }

    QJsonObject status() const {
        QJsonArray volumes;
        for (const Volume &v : m_volumes)
            volumes << QJsonObject{{"from", v.from}, {"size", v.size}, {"kind", v.kind}, {"read", v.read}};
        QJsonObject s{{"event", "status"},
                      {"state", m_state},
                      {"drive", m_driveJson},
                      {"copy", m_copyPath},
                      {"volumes", volumes},
                      {"notes", QJsonArray::fromStringList(m_notes)},
                      {"counts", m_catalog.counts()},
                      {"scanned", m_scanned},
                      {"badReads", m_file ? m_file->badReads() : 0},
                      {"stopping", m_stopping},
                      {"error", m_error},
                      {"restored", m_restored},
                      {"tools", QJsonObject{{"photorec", !Carver::program().isEmpty()},
                                            {"ddrescue", !Copier::program().isEmpty()}}}};
        if (busy()) s["progress"] = QJsonObject{{"fraction", m_fraction}, {"seconds", m_since.elapsed() / 1000}};
        return s;
    }

    // Once a second while something runs
    void beat() {
        if (m_state == "deep" && m_file && m_volume < m_volumes.size()) {
            qint64 all = 0, before = 0;
            for (qsizetype i = 0; i < m_volumes.size(); ++i) {
                if (locked(m_volumes[i])) continue;
                all += m_volumes[i].size;
                if (i < m_volume) before += m_volumes[i].size;
            }
            const qint64 inside =
                std::clamp<qint64>(m_file->furthest() - m_volumes[m_volume].from, 0, m_volumes[m_volume].size);
            m_fraction = all > 0 ? double(before + inside) / double(all) : -1;
        } else if (m_state == "copying") {
            m_fraction = m_copier.percent() / 100;
        } else if (m_state == "restoring" && m_restorer) {
            m_fraction =
                m_restoreBytes > 0 ? std::min(1.0, double(m_restorer->bytesDone()) / double(m_restoreBytes)) : -1;
        }
        if (m_file && m_file->gone() && !m_stopping) {
            m_error = "The drive was unplugged. What was found so far is still listed, but it can't be restored "
                      "without the drive.";
            m_stopping = true;
            halt();
        }
        changed();
    }

    // ---- the drive
    QJsonObject listDrives() {
        QString error;
        m_drives = drives::list(&error);
        if (!error.isEmpty()) throw Refusal{error};
        QJsonArray all;
        for (const drives::Drive &d : std::as_const(m_drives)) all << d.toJson();
        return {{"drives", all}};
    }

    void open(const QJsonObject &c) {
        const QString image = c["image"].toString();
        if (!image.isEmpty()) {
            if (!image.startsWith('/')) throw Refusal{"The image needs its full path"};
            // Without waiting: opening a pipe would hang
            const int fd = ::open(QFile::encodeName(image).constData(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);
            struct stat info{};
            if (fd < 0 || fstat(fd, &info) != 0 || !S_ISREG(info.st_mode)) {
                if (fd >= 0) ::close(fd);
                throw Refusal{"That isn't a disk image that can be read"};
            }
            closeDrive();
            use(fd, QJsonObject{{"id", ""},
                                {"name", QFileInfo(image).fileName()},
                                {"size", qint64(info.st_size)},
                                {"media", "image"},
                                {"chance", "good"}});
            return;
        }
        // Asked again now, not taken from an old list: "sdb" may be another drive by now.
        listDrives();
        const auto it = std::find_if(m_drives.cbegin(), m_drives.cend(),
                                     [&](const drives::Drive &d) { return d.id == c["drive"].toString(); });
        if (it == m_drives.cend()) throw Refusal{"That drive isn't connected any more"};
        if (it->system) throw Refusal{"This computer runs from that drive, so it can't be opened while it is on"};
        closeDrive();
        const drives::Drive drive = *it;
        enter("opening");
        drives::open(drive, this, [this, drive](int fd, const QString &error) {
            enter("idle");
            if (fd >= 0) {
                m_serial = drive.serial;
                m_disk = drive.id;
                use(fd, drive.toJson());
            } else {
                m_error = error;
            }
            changed();
        });
    }

    void use(int fd, const QJsonObject &drive) {
        auto file = std::make_unique<DriveFile>(fd, m_shown);
        QString error;
        if (!file->start(&error)) {
            file.reset();
            ::close(fd);
            m_error = error;
            return changed();
        }
        m_file = std::move(file);
        m_fd = fd;
        m_driveJson = drive;
        enter("open");
    }

    void closeDrive() {
        m_file.reset(); // before the drive it reads from
        if (m_fd >= 0) ::close(m_fd);
        m_fd = -1;
        m_driveJson = {};
        m_catalog.clear();
        m_volumes.clear();
        m_notes.clear();
        m_restored = {};
        m_error.clear();
        m_scanned.clear();
        m_copyPath.clear();
        m_serial.clear();
        m_disk.clear();
        enter("idle");
    }

    // Everything stops at a safe place; the signals that follow put the state right.
    void halt() {
        if (m_scan.state() != QProcess::NotRunning) m_scan.kill();
        m_carver.stop();
        m_copier.stop();
        if (m_restorer) m_restorer->stop();
    }

    // ---- writing somewhere: never to the drive that is being saved
    void checkFolder(const QString &folder) {
        if (!folder.startsWith('/')) throw Refusal{"The folder needs its full path"};
        QString there = folder;
        while (!QFileInfo::exists(there)) there = QFileInfo(there).path();
        if (!m_disk.isEmpty() && disksOf(QFile::encodeName(there)).contains(m_disk))
            throw Refusal{
                "That folder is on the drive that is being recovered. Writing there would destroy what is still on "
                "it: choose another drive"};
        const QFileInfo info(there);
        if (!info.isDir() || !info.isWritable()) throw Refusal{"You can't write in " + there};
    }

    static QString fileWords(QString s) {
        static const QRegularExpression odd("[^A-Za-z0-9]+");
        s = s.replace(odd, "-").left(60);
        while (s.startsWith('-')) s.remove(0, 1);
        while (s.endsWith('-')) s.chop(1);
        return s.isEmpty() ? QString("drive") : s;
    }

    QJsonObject places() const {
        QJsonArray all;
        QSet<QByteArray> seen;
        const auto add = [&](const QString &folder, const QString &name) {
            const QStorageInfo at(folder);
            if (!at.isValid() || at.isReadOnly() || seen.contains(at.device()) || !QFileInfo(folder).isWritable())
                return;
            if (!m_disk.isEmpty() && disksOf(QFile::encodeName(folder)).contains(m_disk)) return;
            seen << at.device();
            all << QJsonObject{{"folder", folder}, {"name", name}, {"free", at.bytesAvailable()}};
        };
        add(QDir::homePath(), "Home folder");
        for (const QStorageInfo &v : QStorageInfo::mountedVolumes())
            if (v.rootPath().startsWith("/run/media/") || v.rootPath().startsWith("/media/") ||
                v.rootPath().startsWith("/mnt/"))
                add(v.rootPath(), v.displayName());
        return {{"places", all}};
    }

    // ---- copying
    void copy(const QString &folder) {
        if (!m_file || m_disk.isEmpty()) throw Refusal{"Open a drive first"};
        if (!m_copyPath.isEmpty()) throw Refusal{"This drive has been copied already"};
        if (Copier::program().isEmpty())
            throw Refusal{"Copying needs GNU ddrescue (the ddrescue package, gddrescue on Debian and Ubuntu)"};
        checkFolder(folder);
        if (!QDir().mkpath(folder)) throw Refusal{"Can't make the folder " + folder};
        const QString name = fileWords(m_driveJson["name"].toString() + '-' + m_serial);
        const QString path = folder + '/' + name + ".img";
        struct stat old{};
        const qint64 there = stat(QFile::encodeName(path).constData(), &old) == 0 ? qint64(old.st_blocks) * 512 : 0;
        if (there > 0 && !QFileInfo::exists(path + ".map"))
            throw Refusal{path + " exists already, and CoolPilot didn't make it"};
        const qint64 needed = m_file->size() - there, room = QStorageInfo(folder).bytesAvailable();
        if (room < needed)
            throw Refusal{
                QString("The copy needs up to %1 GB and %2 has %3 GB free. Scan the drive directly instead, or use a "
                        "bigger drive for the copy")
                    .arg(needed / 1'000'000'000 + 1)
                    .arg(folder)
                    .arg(room / 1'000'000'000)};
        m_copying = path;
        m_error.clear();
        enter("copying");
        m_copier.start(m_file->whole(), path);
    }

    void copyEnded(bool whole, const QString &error) {
        if (m_state != "copying") return;
        enter("open");
        if (!error.isEmpty() && m_error.isEmpty()) m_error = error;
        if (!whole) return;
        const int fd = ::open(QFile::encodeName(m_copying).constData(), O_RDONLY | O_CLOEXEC);
        struct stat info{};
        if (fd < 0 || fstat(fd, &info) != 0 || info.st_size != m_file->size()) {
            if (fd >= 0) ::close(fd);
            m_error = "The copy was made but can't be read, so the drive itself stays open.";
            return;
        }
        // From here on the old drive rests: it is closed, and everything comes from the copy.
        const QJsonObject drive = m_driveJson;
        const qint64 unread = Copier::unread(m_copying + ".map");
        closeDrive();
        use(fd, drive);
        m_copyPath = m_copying;
        if (unread > 0)
            note(QString("%1 kB of the drive could not be read. Files stored there will have gaps.")
                     .arg(unread / 1000 + 1));
    }

    // ---- scanning
    void scan(bool deep) {
        if (!m_file) throw Refusal{"Open a drive first"};
        if (deep && Carver::program().isEmpty()) throw Refusal{"The deep scan needs PhotoRec (the testdisk package)"};
        m_deep = deep;
        m_error.clear();
        m_restored = {};
        if (deep && m_scanned == "quick") return startDeep(); // the first half has been done
        m_catalog.clear();
        m_volumes.clear();
        m_notes.clear();
        m_scanBuffer.clear();
        m_scanDone = false;
        m_scanned.clear();
        enter("quick");
        m_scan.setStandardErrorFile(QProcess::nullDevice());
        m_scan.start(QCoreApplication::applicationFilePath(), {"scan", m_file->whole()});
    }

    void readScan() {
        m_scanBuffer += m_scan.readAllStandardOutput();
        qsizetype from = 0;
        for (qsizetype end; (end = m_scanBuffer.indexOf('\n', from)) >= 0; from = end + 1) {
            const QJsonObject line = QJsonDocument::fromJson(m_scanBuffer.mid(from, end - from)).object();
            if (line.contains("file")) {
                m_catalog.add(Entry::fromJson(line["file"].toObject()));
            } else if (line.contains("volume")) {
                const QJsonObject v = line["volume"].toObject();
                m_volumes << Volume{v["from"].toInteger(), v["size"].toInteger(), v["kind"].toString(),
                                    v["read"].toBool()};
            } else if (line.contains("trouble")) {
                note("Part of the drive's own records is damaged, so some names may be missing.");
            } else if (line.contains("done")) {
                m_scanDone = true;
            }
        }
        m_scanBuffer.remove(0, from);
        changed();
    }

    void scanEnded(int code, QProcess::ExitStatus how) {
        if (m_state != "quick") return;
        readScan();
        if (m_stopping) return enter("open");
        if (!m_scanDone || code != 0 || how == QProcess::CrashExit)
            note("The drive's own records are damaged, and reading them stopped early. A deep scan doesn't need them.");
        if (m_volumes.isEmpty()) m_volumes << Volume{0, m_file->size(), {}, false};
        for (const Volume &v : std::as_const(m_volumes))
            if (locked(v))
                note(QString("A part of this drive is encrypted (%1). CoolPilot can't look inside it yet.")
                         .arg(v.kind == "luks" ? "LUKS" : "BitLocker"));
        m_scanned = "quick";
        if (m_deep) return startDeep();
        enter("open");
    }

    void startDeep() {
        enter("deep");
        m_volume = -1;
        nextVolume();
    }

    void nextVolume() {
        if (m_state != "deep") return;
        do ++m_volume;
        while (m_volume < m_volumes.size() && locked(m_volumes[m_volume]));
        if (m_stopping || m_volume >= m_volumes.size()) {
            if (!m_stopping) m_scanned = "deep";
            return enter("open");
        }
        const Volume &v = m_volumes[m_volume];
        // What is in use is left out where PhotoRec can tell, so files that were never deleted aren't listed.
        const bool freeOnly = v.read && QStringList{"ntfs", "fat", "exfat", "ext"}.contains(v.kind);
        if (!freeOnly)
            note("CoolPilot can't tell which files on this drive were deleted, so the deep scan lists files that were "
                 "not deleted too.");
        m_file->resetFurthest();
        m_carver.start(m_file->part(v.from, v.size), v.from, freeOnly, m_work + "/photorec");
    }

    // ---- restoring
    void restore(const QJsonObject &c) {
        if (!m_file) throw Refusal{"Open a drive first"};
        const QString folder = c["folder"].toString();
        checkFolder(folder);
        QVector<Entry> chosen;
        if (c.contains("ids")) {
            for (const QJsonValue &id : c["ids"].toArray())
                if (const Entry *e = m_catalog.at(id.toInt())) chosen << *e;
        } else {
            for (const int n : m_catalog.matching(Catalog::Filter::fromJson(c))) chosen << *m_catalog.at(n);
        }
        if (chosen.isEmpty()) throw Refusal{"Nothing is chosen"};
        qint64 bytes = 0;
        for (const Entry &e : std::as_const(chosen)) bytes += e.size;
        QString there = folder;
        while (!QFileInfo::exists(there)) there = QFileInfo(there).path();
        const qint64 room = QStorageInfo(there).bytesAvailable();
        if (bytes > room)
            throw Refusal{
                QString("These files need %1 MB and there are %2 MB free there. Choose fewer files or another drive")
                    .arg(bytes / 1'000'000 + 1)
                    .arg(room / 1'000'000)};
        // In the order they lie on the drive: a hard disk then reads instead of jumping about.
        std::stable_sort(chosen.begin(), chosen.end(),
                         [](const Entry &a, const Entry &b) { return a.place() < b.place(); });
        const QString dated = QString("%1/Recovered %2 %3")
                                  .arg(folder, fileWords(m_driveJson["name"].toString()),
                                       QDateTime::currentDateTime().toString("yyyy-MM-dd HH-mm-ss"));
        QString target = dated;
        for (int n = 2; QFileInfo::exists(target); ++n) target = QString("%1 (%2)").arg(dated).arg(n);
        m_error.clear();
        m_restored = {};
        m_restoreBytes = bytes;
        m_restorer = std::make_unique<Restorer>(m_fd, m_file->whole(), target);
        enter("restoring");
        m_thread = QThread::create([this, chosen] { m_report = m_restorer->run(chosen); });
        connect(m_thread, &QThread::finished, this, [this, target] {
            m_thread->deleteLater();
            m_thread = nullptr;
            m_restorer.reset();
            m_restored = QJsonObject{{"folder", target},
                                     {"verified", m_report.verified},
                                     {"restored", m_report.restored},
                                     {"damaged", m_report.damaged},
                                     {"failed", m_report.failed},
                                     {"bytes", m_report.bytes},
                                     {"stopped", m_report.stopped},
                                     {"problems", m_report.problems}};
            if (!m_report.error.isEmpty()) m_error = m_report.error;
            enter("open");
        });
        m_thread->start();
    }

    QSocketNotifier m_input{STDIN_FILENO, QSocketNotifier::Read};
    QByteArray m_buffer;
    QTimer m_tell, m_beat;
    QElapsedTimer m_since;
    std::unique_ptr<SleepInhibitor> m_awake;

    QString m_state = "idle";   // idle | opening | open | copying | quick | deep | restoring
    QString m_error, m_scanned; // "", "quick" or "deep"
    QStringList m_notes;
    bool m_stopping = false, m_entered = false;
    double m_fraction = -1;

    QString m_shown, m_work;
    QList<drives::Drive> m_drives;
    QJsonObject m_driveJson;
    QString m_serial, m_disk; // the disk that must not be written to; "" for an image
    int m_fd = -1;
    std::unique_ptr<DriveFile> m_file;
    QString m_copying, m_copyPath;
    Copier m_copier;

    QProcess m_scan;
    QByteArray m_scanBuffer;
    bool m_deep = false, m_scanDone = false;
    QVector<Volume> m_volumes;
    qsizetype m_volume = 0;
    Carver m_carver;
    Catalog m_catalog;

    std::unique_ptr<Restorer> m_restorer;
    Restorer::Report m_report;
    QThread *m_thread = nullptr;
    qint64 m_restoreBytes = 0;
    QJsonObject m_restored;
};

} // namespace

int runWorker() {
    Worker worker;
    return QCoreApplication::exec();
}
