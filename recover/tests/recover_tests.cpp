// The recovery helper on small images made here: the parts by themselves, and the real program from opening an image
// to the restored files. No drive is touched.
#include "carver.h"
#include "catalog.h"
#include "copier.h"
#include "disks.h"
#include "drives.h"
#include "filetype.h"
#include "judge.h"
#include "restorer.h"
#include "wipetag.h"

#include <QCryptographicHash>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QDBusUnixFileDescriptor>
#include <QDBusVirtualObject>
#include <QDir>
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QProcess>
#include <QRandomGenerator>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>
#include <QtEndian>

#include <atomic>
#include <fcntl.h>
#include <unistd.h>
#include <zlib.h>

using Properties = QMap<QString, QVariantMap>;
using Objects = QMap<QDBusObjectPath, Properties>;
Q_DECLARE_METATYPE(Properties)
Q_DECLARE_METATYPE(Objects)

namespace {

template <typename T> QByteArray big(T v) {
    QByteArray b(sizeof v, 0);
    qToBigEndian(v, b.data());
    return b;
}
template <typename T> QByteArray little(T v) {
    QByteArray b(sizeof v, 0);
    qToLittleEndian(v, b.data());
    return b;
}
quint32 crcOf(const QByteArray &b) {
    return quint32(crc32(0, reinterpret_cast<const Bytef *>(b.constData()), uInt(b.size())));
}
QByteArray noise(int size, quint32 seed) {
    QRandomGenerator random(seed);
    QByteArray b(size, 0);
    for (char &c : b) c = char(random.bounded(1, 255));
    return b;
}

// Not a picture anyone could look at, but every part has its right checksum.
QByteArray png(int size, quint32 seed) {
    const auto part = [](const QByteArray &body) { return big(quint32(body.size() - 4)) + body + big(crcOf(body)); };
    return QByteArray("\x89PNG\r\n\x1a\n") + part("IHDR" + QByteArray(13, 1)) + part("IDAT" + noise(size, seed)) +
           part("IEND");
}
QByteArray jpeg(int size, quint32 seed) {
    return QByteArray("\xff\xd8\xff\xe0", 4) + big(quint16(16)) + QByteArray(14, 'J') + QByteArray("\xff\xda", 2) +
           big(quint16(8)) + QByteArray(6, 1) + noise(size, seed).replace('\xff', 'x') + QByteArray("\xff\xd9", 2);
}
QByteArray zip(const QByteArray &name, const QByteArray &body) {
    QByteArray packed = qCompress(body).mid(4 + 2); // Qt's length and zlib's header; its checksum is at the end
    packed.chop(4);
    const QByteArray facts = little(crcOf(body)) + little(quint32(packed.size())) + little(quint32(body.size())) +
                             little(quint16(name.size())) + little(quint16(0));
    const QByteArray how = little(quint16(20)) + little(quint16(0)) + little(quint16(8)) + little(quint32(0));
    const QByteArray member = "PK\x03\x04" + how + facts + name + packed;
    const QByteArray entry = "PK\x01\x02" + little(quint16(20)) + how + facts + QByteArray(14, '\0') + name;
    // the 14: comment length, disk, attributes, and where the member begins (0)
    return member + entry + "PK\x05\x06" + little(quint32(0)) + little(quint16(1)) + little(quint16(1)) +
           little(quint32(entry.size())) + little(quint32(member.size())) + little(quint16(0));
}

// A FAT16 drive as a camera would leave it, written byte by byte so the test needs no other program.
class FatImage {
public:
    static constexpr int SECTOR = 512, CLUSTER = 2048, CLUSTERS = 8000, FAT_SECTORS = 32, ROOT_ENTRIES = 512;
    static constexpr int FAT = SECTOR, ROOT = SECTOR * (1 + FAT_SECTORS), DATA = ROOT + ROOT_ENTRIES * 32;

    FatImage() : m_bytes(DATA + CLUSTERS * CLUSTER, '\0') {
        QByteArray boot = QByteArray("\xeb\x3c\x90MSDOS5.0", 11) + little(quint16(SECTOR)) + char(CLUSTER / SECTOR) +
                          little(quint16(1)) + '\1' + little(quint16(ROOT_ENTRIES)) +
                          little(quint16(m_bytes.size() / SECTOR)) + '\xf8' + little(quint16(FAT_SECTORS)) +
                          QByteArray(12, '\0') + QByteArray("\x80\0\x29", 3) + "1234NO NAME    FAT16   ";
        put(0, boot);
        put(510, QByteArray("\x55\xaa", 2));
        put(FAT, little(quint16(0xfff8)) + little(quint16(0xffff)));
    }
    int place(int cluster) const { return DATA + (cluster - 2) * CLUSTER; }
    void put(qsizetype at, const QByteArray &bytes) { m_bytes.replace(at, bytes.size(), bytes); }
    // `folder` is the byte its entries begin at; `name` is 8 + 3 letters. Deleted: as every system does it, the name's
    // first letter goes and the clusters are free again, but the contents stay.
    void add(int folder, int slot, const QByteArray &name, int cluster, const QByteArray &body, bool deleted,
             bool isFolder = false) {
        QByteArray e = name;
        if (deleted) e[0] = '\xe5';
        e += (isFolder ? '\x10' : '\x20') + QByteArray(10, '\0') + little(quint16(0)) + little(quint16(0x5a21)) +
             little(quint16(cluster)) + little(quint32(isFolder ? 0 : body.size()));
        put(folder + slot * 32, e);
        put(place(cluster), body);
        const int count = int(qMax<qsizetype>(1, (body.size() + CLUSTER - 1) / CLUSTER));
        for (int i = 0; i < count && !deleted; ++i)
            put(FAT + (cluster + i) * 2, little(quint16(i + 1 < count ? cluster + i + 1 : 0xffff)));
    }
    const QByteArray &bytes() const { return m_bytes; }

private:
    QByteArray m_bytes;
};

QByteArray hash(const QByteArray &b) { return QCryptographicHash::hash(b, QCryptographicHash::Sha256); }
QByteArray contents(const QString &path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray("missing: " + path.toUtf8());
}
void write(const QString &path, const QByteArray &bytes) {
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    QCOMPARE(f.write(bytes), bytes.size());
}

// The real helper, talked to as the window does.
class Helper {
public:
    explicit Helper(const QString &home, const QString &path = {}) {
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert("XDG_RUNTIME_DIR", home);
        env.insert("XDG_CACHE_HOME", home + "/cache");
        if (!path.isEmpty()) env.insert("PATH", path + ':' + env.value("PATH"));
        m_process.setProcessEnvironment(env);
        m_process.start(APP_BINARY, {"worker"});
        m_process.waitForStarted();
    }
    ~Helper() {
        m_process.closeWriteChannel();
        if (!m_process.waitForFinished(20000)) qFatal("the helper didn't end");
    }
    QJsonObject ask(QJsonObject command) {
        command["req"] = ++m_request;
        m_process.write(QJsonDocument(command).toJson(QJsonDocument::Compact) + '\n');
        QJsonObject reply;
        QElapsedTimer waited; // not QTRY_VERIFY: that asks once more after it succeeded, and the reply is gone by then
        waited.start();
        while (!take(&reply) && waited.elapsed() < 20000) {
        }
        return reply;
    }
    // The state once the work that was asked for is done
    QJsonObject settled() {
        QElapsedTimer waited;
        waited.start();
        while (m_status["state"] != "open" && m_status["state"] != "idle" && waited.elapsed() < 60000) take(nullptr);
        return m_status;
    }

private:
    bool take(QJsonObject *reply) {
        m_process.waitForReadyRead(20);
        m_buffer += m_process.readAllStandardOutput();
        for (qsizetype end; (end = m_buffer.indexOf('\n')) >= 0;) {
            const QJsonObject line = QJsonDocument::fromJson(m_buffer.left(end)).object();
            m_buffer.remove(0, end + 1);
            if (line["event"] == "status") m_status = line;
            if (reply && line["event"] == "reply" && line["req"] == m_request) {
                *reply = line;
                return true;
            }
        }
        return false;
    }
    QProcess m_process;
    QByteArray m_buffer;
    QJsonObject m_status;
    int m_request = 0;
};

// A stand-in for UDisks2 on a message bus of our own, with one drive: an image called sdz, with sdz1 mounted.
class FakeUDisks : public QDBusVirtualObject {
public:
    explicit FakeUDisks(const QString &image) : m_image(image) {}
    QString introspect(const QString &) const override { return {}; }
    bool handleMessage(const QDBusMessage &m, const QDBusConnection &bus) override {
        const QString what = m.member();
        if (what == "GetManagedObjects") {
            const QString disk = "/org/freedesktop/UDisks2/block_devices/sdz",
                          drive = "/org/freedesktop/UDisks2/drives/Old";
            const auto block = [&](const QByteArray &device, const QString &type) {
                return QVariantMap{{"Device", device + '\0'},
                                   {"Drive", QVariant::fromValue(QDBusObjectPath(drive))},
                                   {"Size", qulonglong(QFileInfo(m_image).size())},
                                   {"IdType", type}};
            };
            const QString on = "org.freedesktop.UDisks2.";
            const Objects all{
                {QDBusObjectPath(drive),
                 {{on + "Drive",
                   {{"Vendor", "Old"}, {"Model", "Disk 500"}, {"Serial", "S1"}, {"ConnectionBus", "usb"}}}}},
                {QDBusObjectPath(disk), {{on + "Block", block("/dev/sdz", {})}}},
                {QDBusObjectPath(disk + '1'), {{on + "Block", block("/dev/sdz1", "vfat")}, {on + "Partition", {}}}}};
            return bus.send(m.createReply(QVariant::fromValue(all)));
        }
        calls << what + ' ' + m.path().section('/', -1);
        if (what == "Unmount") {
            mounted = false;
            return bus.send(m.createReply());
        }
        if (what != "OpenDevice") return false;
        const QVariantMap options = qdbus_cast<QVariantMap>(m.arguments().value(1));
        if (m.arguments().value(0) != "r" || !(options["flags"].toInt() & O_EXCL))
            return bus.send(m.createErrorReply("org.test.Wrong", "not opened for reading only, and alone"));
        if (refuse) return bus.send(m.createErrorReply("org.freedesktop.UDisks2.Error.NotAuthorizedDismissed", "No"));
        if (mounted)
            return bus.send(m.createErrorReply("org.freedesktop.UDisks2.Error.Failed", "Device or resource busy"));
        const int fd = open(QFile::encodeName(m_image).constData(), (writable ? O_RDWR : O_RDONLY) | O_CLOEXEC);
        const bool sent = bus.send(m.createReply(QVariant::fromValue(QDBusUnixFileDescriptor(fd))));
        close(fd);
        return sent;
    }
    std::atomic<bool> refuse = false, writable = false, mounted = false;
    QStringList calls;

private:
    QString m_image;
};

} // namespace

class RecoverTests : public QObject {
    Q_OBJECT
    QProcess m_bus;
    QString m_address;

private slots:
    // Nothing here talks to this computer's own message bus, or to its drives.
    void initTestCase() {
        qDBusRegisterMetaType<Properties>();
        qDBusRegisterMetaType<Objects>();
        qputenv("DBUS_SYSTEM_BUS_ADDRESS", "unix:path=/nonexistent");
        m_bus.start("dbus-daemon", {"--session", "--nofork", "--print-address"});
        if (!m_bus.waitForStarted() || !m_bus.waitForReadyRead()) return;
        m_address = QString::fromLatin1(m_bus.readLine()).trimmed();
        qputenv("DBUS_SYSTEM_BUS_ADDRESS", m_address.toLatin1());
    }
    void cleanupTestCase() {
        m_bus.kill();
        m_bus.waitForFinished();
    }

    void checksumsTellWholeFromBroken() {
        QTemporaryDir dir;
        const QByteArray whole = png(50000, 1),
                         packed = zip("word/document.xml", QByteArray(90000, 'a') + noise(9000, 2));
        const auto check = [&](const QByteArray &bytes) {
            write(dir.filePath("f"), bytes);
            return filetype::check(dir.filePath("f"));
        };
        QCOMPARE(check(whole), filetype::Check::Good);
        QCOMPARE(check(packed), filetype::Check::Good);
        for (const QByteArray &original : {whole, packed}) {
            QByteArray broken = original;
            broken[broken.size() / 2] = char(broken[broken.size() / 2] ^ 1);
            QCOMPARE(check(broken), filetype::Check::Bad);
            QCOMPARE(check(original.chopped(100)), filetype::Check::Bad);
        }
        QCOMPARE(check(jpeg(9000, 3)), filetype::Check::CantTell); // nothing in a JPEG can prove it
        QCOMPARE(check(jpeg(9000, 3).chopped(50)), filetype::Check::Bad);
        QCOMPARE(check("plain words"), filetype::Check::CantTell);
        // Nothing here may crash or hang on nonsense that begins like the real thing.
        for (quint32 seed = 0; seed < 300; ++seed)
            for (const QByteArray &start :
                 {whole.left(8), packed.left(4), jpeg(10, 1).left(3), QByteArray("\x1f\x8b\x08")})
                QVERIFY(check(start + noise(int(seed) * 7, seed) + packed.right(22)) != filetype::Check::Good);
    }

    void namesAreMatchedWithContents() {
        QCOMPARE(filetype::sniff(png(10, 1)), QString("png"));
        QCOMPARE(filetype::sniff("hello"), QString());
        QCOMPARE(filetype::fits("jpeg", jpeg(10, 1)), filetype::Fit::Yes);
        QCOMPARE(filetype::fits("docx", zip("a", "b")), filetype::Fit::Yes);
        QCOMPARE(filetype::fits("jpg", "hello, this is no picture"), filetype::Fit::No);
        QCOMPARE(filetype::fits("txt", "hello"), filetype::Fit::Unknown);
        QCOMPARE(filetype::kindOf("heic"), QString("photo"));
        QCOMPARE(filetype::kindOf("xyz"), QString("other"));
        QCOMPARE(filetype::extensionOf("/a/Photo.JPG"), QString("jpg"));
        QCOMPARE(filetype::extensionOf(".hidden"), QString());
    }

    void judgesWhatIsLeft() {
        QByteArray drive(100000, '\0');
        const ReadAt read = [&](qint64 at, qint64 n) { return drive.mid(at, n); };
        Entry e;
        e.name = "a.png";
        e.size = 20000;
        e.runs = {{0, 20480}};
        QCOMPARE(judge(e, false, read), Entry::State::Lost); // an SSD's zeros
        drive.replace(0, 20000, png(19943, 1).left(20000));
        QCOMPARE(judge(e, false, read), Entry::State::Good);
        QCOMPARE(judge(e, true, read), Entry::State::Damaged);
        e.name = "a.jpg";
        QCOMPARE(judge(e, false, read), Entry::State::Damaged); // it doesn't begin like one
        e.name = "a.txt";
        QCOMPARE(judge(e, false, read), Entry::State::Unknown);
        for (int at = 0; at < 20480; at += WIPE_TAG_BLOCK)
            for (int i = 0; i < 8; ++i) {
                drive[at + i] = WIPE_TAG_TEXT[i];
                drive[at + 8 + i] = char(~WIPE_TAG_TEXT[i]);
            }
        QCOMPARE(judge(e, false, read), Entry::State::Lost);
        e.runs = {{99000, 20480}};
        QCOMPARE(judge(e, false, read), Entry::State::Damaged); // it ends outside the drive
        e.runs = {{5, 3}, {-1, 2}, {50, 10}};
        e.size = 12;
        drive.replace(5, 3, "abc");
        drive.replace(50, 7, "defghij");
        QCOMPARE(readFile(e, 0, 100, read), QByteArray("abc\0\0defghij", 12));
        QCOMPARE(readFile(e, 4, 3, read), QByteArray("\0de", 3));
    }

    void photorecReportsAreRead() {
        const QByteArray one =
            "<fileobject>\n<filename>f0000008.png</filename>\n<filesize>700</filesize>\n<byte_runs>\n"
            "<byte_run offset='0' img_offset='4096' len='512'/>\n<byte_run offset='512' "
            "img_offset='9216' len='512'/>\n</byte_runs>\n</fileobject>\n";
        const QByteArray two =
            "<fileobject>\n<filename>f0000090_Tom &amp; me.docx</filename>\n<filesize>5</filesize>\n"
            "<byte_runs>\n<byte_run offset='0' img_offset='46080' len='512'/>\n</byte_runs>\n</fileobject>";
        qsizetype used = 0;
        QStringList files;
        QVector<Entry> found = Carver::parseReport("<dfxml>" + one + two.left(90), 1000, &used, &files);
        QCOMPARE(found.size(), 1);
        QCOMPARE(used, 7 + one.trimmed().size()); // the second one isn't finished yet
        QCOMPARE(files, QStringList("f0000008.png"));
        QCOMPARE(found[0].name, QString("photo-0000008.png"));
        QCOMPARE(found[0].runs[1].from, 10216);
        QCOMPARE(found[0].size, 700);
        found = Carver::parseReport(two, 0, &used);
        QCOMPARE(found[0].name, QString("Tom & me.docx"));
        QVERIFY(Carver::parseReport("<fileobject><filesize>99999</filesize></fileobject>", 0, &used).isEmpty());
        // A filesystem's own records aren't files.
        QVERIFY(Carver::parseReport(QByteArray(one).replace(".png", ".mft"), 0, &used).isEmpty());
        QCOMPARE(used, one.trimmed().size());
    }

    void ddrescueIsRead() {
        QCOMPARE(Copier::parsePercent("pct rescued:    3.10%, read\n\x1b[Apct rescued:   66.91%, read errors: 0"),
                 66.91);
        QCOMPARE(Copier::parsePercent("nothing"), -1.0);
        QTemporaryDir dir;
        write(dir.filePath("m"),
              "# Mapfile\n0x00 +  1\n# pos size status\n0x0000 0x1000 +\n0x1000 0x0200 -\n0x1200 0x100 *\n");
        QCOMPARE(Copier::unread(dir.filePath("m")), 0x300);
    }

    void ddrescueCopiesAndGoesOn() {
        if (Copier::program().isEmpty()) QSKIP("ddrescue isn't installed");
        QTemporaryDir dir;
        const QString drive = dir.filePath("drive"), copy = dir.filePath("copy.img");
        QByteArray bytes(3'000'000, '\0'); // ends in zeros, which are left out of the copy but count for its size
        for (int i = 0; i < 1'000'000; ++i) bytes[i] = char(i * 7 + i / 256);
        write(drive, bytes);
        Copier copier;
        QSignalSpy done(&copier, &Copier::finished);
        copier.start(drive, copy);
        QVERIFY(done.wait(20000));
        QCOMPARE(done.takeFirst(), QVariantList({true, QString()}));
        QCOMPARE(contents(copy), bytes);
        QCOMPARE(Copier::unread(copy + ".map"), 0);
        QCOMPARE(copier.percent(), 100.0);
        // Its map remembers what is done: nothing is read again.
        write(drive, QByteArray(3'000'000, 'x'));
        copier.start(drive, copy);
        QVERIFY(done.wait(20000));
        QCOMPARE(done.takeFirst(), QVariantList({true, QString()}));
        QCOMPARE(contents(copy), bytes);
    }

    void oneFileIsListedOnce() {
        Catalog all;
        Entry whole;
        whole.name = "beach.jpg";
        whole.folder = "Holiday";
        whole.size = 10;
        whole.runs = {{4096, 512}};
        whole.state = Entry::State::Good;
        Entry damaged = whole;
        damaged.name = "party.jpg";
        damaged.runs = {{8192, 512}};
        damaged.state = Entry::State::Damaged;
        Entry lost = whole;
        lost.name = "gone.txt";
        lost.runs = {{-1, 512}};
        lost.state = Entry::State::Lost;
        all.add(whole);
        all.add(damaged);
        all.add(lost);
        Entry carved = whole;
        carved.name = "photo-8.jpg";
        carved.folder.clear();
        carved.named = false;
        all.addCarved(carved);
        QCOMPARE(all.size(), 3);
        carved.runs = {{8192, 512}};
        all.addCarved(carved);
        QCOMPARE(all.size(), 4);
        QCOMPARE(all.at(4)->name, QString("party.jpg")); // found whole by its contents, and it gets its name back
        QCOMPARE(all.at(4)->folder, QString("Holiday"));
        QCOMPARE(all.matching({"HOLI", "", ""}).size(), 4);
        QCOMPARE(all.matching({"", "photo", "usable"}).size(), 3);
        QCOMPARE(all.matching({"", "", "lost"}), QVector<int>{3});
        const QJsonObject page = all.page({"", "", "usable"}, "name", 1, 1);
        QCOMPARE(page["total"].toInt(), 3);
        QCOMPARE(page["items"].toArray().size(), 1);
        QCOMPARE(all.at(0), nullptr);
        QCOMPARE(all.at(5), nullptr);
    }

    void namesFromTheDriveAreNotTrusted() {
        QCOMPARE(Restorer::safeName(".."), QString("_"));
        QCOMPARE(Restorer::safeName("../../etc/passwd"), QString(".._.._etc_passwd"));
        QCOMPARE(Restorer::safeName("a\nb\x1b[1m.txt"), QString("a_b_[1m.txt"));
        QCOMPARE(Restorer::safeName(QString("photo") + QChar(0x202e) + "gpj.exe"), QString("photo_gpj.exe"));
        const QString longName = Restorer::safeName(QString(400, QChar(0x00e9)) + ".jpg");
        QVERIFY(longName.toUtf8().size() <= 235 && longName.endsWith(".jpg"));

        QTemporaryDir dir;
        write(dir.filePath("drive"), "0123456789");
        const int fd = open(dir.filePath("drive").toUtf8().constData(), O_RDONLY);
        Entry e;
        e.size = 4;
        e.runs = {{2, 4}};
        QVector<Entry> entries;
        for (const char *folder : {"../../up", "/abs", "a/../../b", "same", "same"}) {
            e.folder = folder;
            e.name = "f.txt";
            entries << e;
        }
        e.folder = "same/f.txt"; // a folder with the name of a file
        entries << e;
        Restorer r(fd, {}, dir.filePath("out"));
        const auto report = r.run(entries);
        ::close(fd);
        QCOMPARE(report.restored, 6);
        QCOMPARE(QDir(dir.path()).entryList(QDir::AllEntries | QDir::NoDotAndDotDot), QStringList({"drive", "out"}));
        QCOMPARE(contents(dir.filePath("out/same/f.txt")), QByteArray("2345"));
        QCOMPARE(contents(dir.filePath("out/same/f (2).txt")), QByteArray("2345"));
        QCOMPARE(contents(dir.filePath("out/_/_/up/f.txt")), QByteArray("2345"));
        QVERIFY(!QFileInfo(dir.filePath("out/same/f.txt")).isExecutable());
        // and it never writes into a folder that is there already
        QVERIFY(!Restorer(fd, {}, dir.filePath("out")).run(entries).error.isEmpty());
    }

    // An old Downloads folder holds "film.mkv" and what the browser left of an earlier try.
    void restoresFilesNamedLikeUnfinishedOnes() {
        QTemporaryDir dir;
        write(dir.filePath("drive"), "0123456789");
        const int fd = open(dir.filePath("drive").toUtf8().constData(), O_RDONLY);
        QVector<Entry> entries;
        for (const char *name : {"film.mkv.part", "film.mkv", ".unfinished.coolpilot", "last.txt"}) {
            Entry e;
            e.name = name;
            e.size = 4;
            e.runs = {{entries.size(), 4}};
            entries << e;
        }
        const auto report = Restorer(fd, {}, dir.filePath("out")).run(entries);
        ::close(fd);
        QCOMPARE(report.failed, 0);
        QCOMPARE(report.restored, 4);
        QCOMPARE(contents(dir.filePath("out/film.mkv.part")), QByteArray("0123"));
        QCOMPARE(contents(dir.filePath("out/film.mkv")), QByteArray("1234"));
        QCOMPARE(contents(dir.filePath("out/last.txt")), QByteArray("3456"));
    }

    void knowsTheDiskOfAFolder() {
        QVERIFY(disksOf("/proc").isEmpty());
        QVERIFY(disksOf("/nonexistent").isEmpty());
        QVERIFY(disksUnder("nonexistent").isEmpty());
    }

    void fromImageToFiles_data() {
        QTest::addColumn<int>("offset");
        QTest::newRow("one filesystem") << 0;
        QTest::newRow("a partition") << 1024 * 1024;
    }
    void fromImageToFiles() {
        if (access("/dev/fuse", R_OK | W_OK) != 0) QSKIP("no FUSE here");
        QFETCH(int, offset);
        const QByteArray beach = png(30000, 11), kept = png(5000, 12), report = zip("a.txt", noise(40000, 13));
        const QByteArray notes = "Buy milk. " + noise(3000, 14), late = noise(4000, 15);
        FatImage fat;
        const int docs = fat.place(100);
        fat.add(FatImage::ROOT, 0, "BEACH   PNG", 200, beach, true);
        fat.add(FatImage::ROOT, 1, "KEPT    PNG", 300, kept, false);
        fat.add(FatImage::ROOT, 2, "DOCS       ", 100, QByteArray(FatImage::CLUSTER, '\0'), false, true);
        fat.add(docs, 0, ".          ", 100, {}, false, true);
        fat.add(docs, 0, ".          ", 100, {}, false, true);
        fat.add(docs, 2, "REPORT  ZIP", 400, report, true);
        fat.add(docs, 3, "NOTES   TXT", 500, notes, true);
        fat.add(FatImage::ROOT, 3, "EMPTY   JPG", 600, QByteArray(9000, '\0'), true);
        fat.add(FatImage::ROOT, 4, "OLD     PNG", 700, png(9000, 16), true);
        fat.add(FatImage::ROOT, 5, "LATE    BIN", 700, late, false); // written where OLD was

        QByteArray disk(offset, '\0');
        disk += fat.bytes();
        if (offset) {
            disk.replace(446, 16,
                         QByteArray("\0\0\0\0\x06\0\0\0", 8) + little(quint32(offset / 512)) +
                             little(quint32(fat.bytes().size() / 512)));
            disk.replace(510, 2, QByteArray("\x55\xaa", 2));
        }
        QTemporaryDir dir;
        write(dir.filePath("old.img"), disk);
        QDir(dir.path()).mkdir("out");
        {
            Helper helper(dir.path());
            QCOMPARE(helper.ask({{"cmd", "scan"}})["error"].toString(), QString("Open a drive first"));
            QVERIFY(helper.ask({{"cmd", "open"}, {"image", "/dev/null"}}).contains("error"));
            QVERIFY(helper.ask({{"cmd", "open"}, {"image", dir.filePath("old.img")}})["ok"].toBool());
            QCOMPARE(helper.settled()["drive"].toObject()["name"].toString(), QString("old.img"));
            QVERIFY(helper.ask({{"cmd", "scan"}, {"deep", false}})["ok"].toBool());
            const QJsonObject after = helper.settled();
            QCOMPARE(after["error"].toString(), QString());
            QCOMPARE(after["volumes"].toArray().size(), 1);
            QCOMPARE(after["volumes"][0]["from"].toInt(), offset);
            QCOMPARE(after["volumes"][0]["kind"].toString(), QString("fat"));

            const QJsonObject page = helper.ask({{"cmd", "results"}, {"count", 100}});
            QHash<QString, QString> states;
            for (const QJsonValue &i : page["items"].toArray())
                states[i["folder"].toString() + '/' + i["name"].toString().toLower().mid(1)] = i["state"].toString();
            QCOMPARE(states.value("/each.png"), QString("good")); // FAT forgets the first letter
            QCOMPARE(states.value("DOCS/eport.zip"), QString("good"));
            QCOMPARE(states.value("DOCS/otes.txt"), QString("unknown"));
            QCOMPARE(states.value("/mpty.jpg"), QString("lost"));
            QVERIFY(states.value("/ld.png") != "good");
            QVERIFY(!states.contains("/ept.png")); // it was never deleted

            QVERIFY(helper.ask({{"cmd", "restore"}, {"folder", "relative"}, {"state", "usable"}}).contains("error"));
            QVERIFY(helper.ask({{"cmd", "restore"}, {"folder", dir.filePath("out")}, {"ids", QJsonArray{999}}})
                        .contains("error"));
            QVERIFY(
                helper.ask({{"cmd", "restore"}, {"folder", dir.filePath("out")}, {"state", "usable"}})["ok"].toBool());
            const QJsonObject done = helper.settled()["restored"].toObject();
            QCOMPARE(done["verified"].toInt(), 2);
            QCOMPARE(done["restored"].toInt(), 1);
            const QString to = done["folder"].toString();
            QVERIFY(to.startsWith(dir.filePath("out/Recovered ")));
            const auto only = [&](const QString &folder, const QString &pattern) {
                const QStringList found = QDir(folder).entryList({pattern}, QDir::Files);
                return found.size() == 1 ? folder + '/' + found[0] : QString("not one: " + pattern);
            };
            QCOMPARE(hash(contents(only(to, "?each.png"))), hash(beach));
            QCOMPARE(hash(contents(only(to + "/DOCS", "?eport.zip"))), hash(report));
            QCOMPARE(hash(contents(only(to + "/DOCS", "?otes.txt"))), hash(notes));
            QVERIFY(contents(to + "/CoolPilot report.txt").contains("VERIFIED"));
        }
        QCOMPARE(hash(contents(dir.filePath("old.img"))), hash(disk)); // not one byte of it changed
        QVERIFY(QDir(dir.filePath("coolpilot-recover")).isEmpty());    // and nothing is left behind
    }

    // Everything the page does with a real drive, up to the copy that takes its place
    void aDriveIsOpenedAndCopied() {
        if (access("/dev/fuse", R_OK | W_OK) != 0) QSKIP("no FUSE here");
        if (m_address.isEmpty()) QSKIP("no dbus-daemon here");
        QTemporaryDir dir;
        const QByteArray beach = png(30000, 31);
        FatImage fat;
        fat.add(FatImage::ROOT, 0, "BEACH   PNG", 200, beach, true);
        write(dir.filePath("drive"), fat.bytes());
        QDir(dir.path()).mkdir("copies");

        FakeUDisks udisks(dir.filePath("drive"));
        QThread thread; // the helper is waited for on this one
        udisks.moveToThread(&thread);
        thread.start();
        QDBusConnection bus = QDBusConnection::connectToBus(m_address, "udisks");
        QVERIFY(bus.registerVirtualObject("/org/freedesktop/UDisks2", &udisks, QDBusConnection::SubPath));
        QVERIFY(bus.registerService("org.freedesktop.UDisks2"));
        const auto clean = qScopeGuard([&] {
            QDBusConnection::disconnectFromBus("udisks");
            thread.quit();
            thread.wait();
        });

        Helper helper(dir.path());
        const QJsonArray drives = helper.ask({{"cmd", "drives"}})["drives"].toArray();
        QCOMPARE(drives.size(), 1);
        QCOMPARE(drives[0]["id"].toString(), QString("sdz"));
        QCOMPARE(drives[0]["name"].toString(), QString("Old Disk 500"));
        QCOMPARE(drives[0]["usb"].toBool(), true);

        QVERIFY(helper.ask({{"cmd", "open"}, {"drive", "sda"}})["error"].toString().contains("isn't connected"));
        udisks.refuse = true;
        QVERIFY(helper.ask({{"cmd", "open"}, {"drive", "sdz"}})["ok"].toBool());
        QVERIFY(helper.settled()["error"].toString().contains("password"));
        udisks.refuse = false;
        udisks.writable = true;
        helper.ask({{"cmd", "open"}, {"drive", "sdz"}});
        QVERIFY(helper.settled()["error"].toString().contains("for writing"));
        udisks.writable = false;
        helper.ask({{"cmd", "open"}, {"drive", "sdz"}});
        const QJsonObject opened = helper.settled();
        QCOMPARE(opened["error"].toString(), QString());
        QCOMPARE(opened["state"].toString(), QString("open"));

        if (Copier::program().isEmpty()) {
            QVERIFY(helper.ask({{"cmd", "copy"}, {"folder", dir.path()}})["error"].toString().contains("ddrescue"));
            return;
        }
        QVERIFY(helper.ask({{"cmd", "copy"}, {"folder", dir.filePath("copies")}})["ok"].toBool());
        const QJsonObject copied = helper.settled();
        QCOMPARE(copied["error"].toString(), QString());
        QCOMPARE(copied["copy"].toString(), dir.filePath("copies/Old-Disk-500-S1.img"));
        QCOMPARE(copied["drive"]["name"].toString(), QString("Old Disk 500"));
        QCOMPARE(contents(copied["copy"].toString()), fat.bytes());
        // From here on the drive isn't needed any more.
        QVERIFY(QFile::remove(dir.filePath("drive")));
        helper.ask({{"cmd", "scan"}, {"deep", false}});
        QCOMPARE(helper.settled()["counts"].toObject()["total"].toInt(), 1);
        helper.ask({{"cmd", "restore"}, {"folder", dir.path()}, {"ids", QJsonArray{1}}});
        QCOMPARE(helper.settled()["restored"].toObject()["verified"].toInt(), 1);
    }

    void whatIsMountedIsUnmountedFirst() {
        if (m_address.isEmpty()) QSKIP("no dbus-daemon here");
        QTemporaryDir dir;
        write(dir.filePath("drive"), "a drive");
        FakeUDisks udisks(dir.filePath("drive"));
        udisks.mounted = true;
        QDBusConnection bus = QDBusConnection::connectToBus(m_address, "udisks2");
        QVERIFY(bus.registerVirtualObject("/org/freedesktop/UDisks2", &udisks, QDBusConnection::SubPath));
        QVERIFY(bus.registerService("org.freedesktop.UDisks2"));
        const auto clean = qScopeGuard([] { QDBusConnection::disconnectFromBus("udisks2"); });

        drives::Drive drive;
        drive.object = "/org/freedesktop/UDisks2/block_devices/sdz";
        int fd = -2;
        QString error;
        const auto then = [&](int opened, const QString &why) {
            fd = opened;
            error = why;
        };
        drives::open(drive, this, then); // something is mounted that the list didn't know of
        QTRY_COMPARE(fd, -1);
        QVERIFY(error.contains("in use"));
        drive.mounted = QStringList{drive.object + '1'};
        drives::open(drive, this, then);
        QTRY_VERIFY(fd >= 0);
        QCOMPARE(udisks.calls, QStringList({"OpenDevice sdz", "Unmount sdz1", "OpenDevice sdz"}));
        char first[8]{};
        QCOMPARE(read(fd, first, 7), 7);
        QCOMPARE(QByteArray(first), QByteArray("a drive"));
        close(fd);
    }

    // With a stand-in for PhotoRec that "finds" one file: what is kept, and that its copies are deleted.
    void deepScanKeepsPlacesNotCopies() {
        if (access("/dev/fuse", R_OK | W_OK) != 0) QSKIP("no FUSE here");
        QTemporaryDir dir;
        const QByteArray picture = png(3000, 21);
        write(dir.filePath("old.img"), QByteArray(4096, 'x') + picture + QByteArray(2'000'000, 'x'));
        QDir(dir.path()).mkdir("bin");
        write(
            dir.filePath("bin/photorec"),
            "#!/bin/sh\nmkdir \"$2.1\"; echo copy >\"$2.1/f0000008.png\"\n"
            "echo \"<fileobject><filename>f0000008.png</filename><filesize>" +
                QByteArray::number(picture.size()) +
                "</filesize><byte_runs><byte_run offset='0' img_offset='4096' len='4096'/></byte_runs></fileobject>\" "
                ">\"$2.1/report.xml\"\nsleep 2\nls \"$2.1\" >'" +
                dir.filePath("left").toUtf8() + "'\n");
        QFile(dir.filePath("bin/photorec")).setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        Helper helper(dir.path(), dir.filePath("bin"));
        helper.ask({{"cmd", "open"}, {"image", dir.filePath("old.img")}});
        QVERIFY(helper.ask({{"cmd", "scan"}, {"deep", true}})["ok"].toBool());
        const QJsonObject status = helper.settled();
        QCOMPARE(status["counts"]["total"].toInt(), 1);
        QCOMPARE(status["scanned"].toString(), QString("deep"));
        QCOMPARE(contents(dir.filePath("left")).trimmed(), QByteArray("report.xml"));
        helper.ask({{"cmd", "restore"}, {"folder", dir.path()}, {"ids", QJsonArray{1}}});
        const QJsonObject done = helper.settled()["restored"].toObject();
        QCOMPARE(done["verified"].toInt(), 1);
        QCOMPARE(contents(done["folder"].toString() + "/photo-0000008.png"), picture);
    }
};

QTEST_GUILESS_MAIN(RecoverTests)
#include "recover_tests.moc"
