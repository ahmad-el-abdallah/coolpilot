#include "cli.h"
#include "driveinfo.h"
#include "filetraits.h"
#include "scanner.h"
#include "wiper.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QTemporaryDir>
#include <QtTest>

#include <cerrno>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/xattr.h>
#include <unistd.h>

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return QDir().mkpath(QFileInfo(path).path()) && file.open(QIODevice::WriteOnly) &&
           file.write(contents) == contents.size();
}

bool link(const QString &target, const QString &path) {
    return QDir().mkpath(QFileInfo(path).path()) && symlink(qPrintable(target), qPrintable(path)) == 0;
}

QByteArray bytes(const QString &path) { return QFile::encodeName(path); }

QByteArray readAll(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray("(missing)");
}

// A folder that stands in for / with one mounted drive, described the way
// the kernel and udev do.
struct FakeSystem {
    QTemporaryDir dir;
    QByteArray mounts;

    QString path(const QString &inside) const { return dir.path() + inside; }
    void disk(const QString &name, const QByteArray &rotational, const QByteArray &removable = "0", bool usb = false,
              const QByteArray &discard = "0", const QByteArray &number = "8:0") {
        const QString device = usb ? "/sys/devices/pci0/usb4/4-1/block/" : "/sys/devices/pci0/ata1/block/";
        write(path(device + name + "/queue/rotational"), rotational + "\n");
        write(path(device + name + "/queue/discard_max_bytes"), discard + "\n");
        write(path(device + name + "/removable"), removable + "\n");
        write(path(device + name + "/dev"), number + "\n");
        link(path(device + name), path("/sys/class/block/" + name));
        write(path("/dev/" + name), {});
    }
    void partition(const QString &disk, const QString &name) {
        const QString parent = QFileInfo(path("/sys/class/block/" + disk)).canonicalFilePath();
        write(parent + "/" + name + "/partition", "1\n");
        link(parent + "/" + name, path("/sys/class/block/" + name));
        write(path("/dev/" + name), {});
    }
    void mapped(const QString &name, const QString &label, const QByteArray &uuid, const QString &below,
                const QByteArray &discard = "0") {
        const QString device = path("/sys/devices/virtual/block/" + name);
        write(device + "/dm/uuid", uuid + "\n");
        write(device + "/queue/rotational", "0\n");
        write(device + "/queue/discard_max_bytes", discard + "\n");
        link(path("/sys/class/block/" + below), device + "/slaves/" + below);
        link(device, path("/sys/class/block/" + name));
        write(path("/dev/" + name), {});
        link("../" + name, path("/dev/mapper/" + label));
    }
    void mount(const QByteArray &source, const QByteArray &type, const QByteArray &options = "rw",
               const QByteArray &number = "0:33") {
        const QByteArray id = QByteArray::number(mounts.count('\n') + 1);
        mounts += id + " 0 " + number + " / /drive" + id + " rw,relatime shared:1 - " + type + " " + source + " " +
                  options + "\n";
    }
    DriveInfo drive(quint64 id = 1) const {
        write(path("/proc/self/mountinfo"), mounts);
        return DriveProbe(dir.path()).drive(id);
    }
};

DriveInfo hardDisk(quint64 id) {
    DriveInfo drive;
    drive.mountId = id;
    drive.mountPoint = "/drive";
    drive.source = "/dev/sda1";
    drive.fsType = "ext4";
    drive.kind = FsKind::InPlace;
    drive.media = Media::Hdd;
    return drive;
}

DriveInfo copyOnWrite(quint64 id) {
    DriveInfo drive = hardDisk(id);
    drive.fsType = "btrfs";
    drive.kind = FsKind::CopyOnWrite;
    return drive;
}

ScanItem scan(const QString &path, DriveSource drives = hardDisk) {
    return Scanner("/home/nobody", std::move(drives)).scan(bytes(path));
}

QVector<ItemResult> wipe(const QVector<ScanItem> &items, WipeOptions options = {}) {
    if (!options.drives) options.drives = hardDisk;
    return Wiper(options).run(items);
}

} // namespace

class EngineTests : public QObject {
    Q_OBJECT

private slots:
    // Drives

    void hardDiskOverUsbInsideVeraCrypt() {
        FakeSystem fake;
        fake.disk("sda", "1", "0", true);
        fake.partition("sda", "sda1");
        write(fake.path("/run/udev/data/b8:0"), "E:ID_BUS=ata\nE:ID_ATA_ROTATION_RATE_RPM=5400\n");
        fake.mapped("dm-1", "veracrypt1", "VERACRYPT-1798026835", "sda1");
        fake.mount("/dev/mapper/veracrypt1", "ntfs3", "rw,uid=1000", "253:1");
        const DriveInfo drive = fake.drive();
        QCOMPARE(drive.media, Media::Hdd);
        QVERIFY(drive.encrypted);
        QVERIFY(!drive.canTrim);
        // Behind a USB adapter, whether it moves data around is hidden.
        QVERIFY(drive.usb);
        QCOMPARE(verdictFor(drive).level, Level::Cleaned);
        QCOMPARE(verdictFor(drive).reason, Reason::UsbHardDisk);
        QVERIFY(verdictFor(drive).overwrite);
    }

    void hardDiskInsideTheComputerIsWiped() {
        FakeSystem fake;
        fake.disk("sda", "1");
        fake.mount("/dev/sda", "ext4", "rw", "8:0");
        QVERIFY(!fake.drive().usb);
        QCOMPARE(verdictFor(fake.drive()).level, Level::Wiped);
    }

    void solidStateWithBtrfsInsideLuks() {
        FakeSystem fake;
        fake.disk("nvme0n1", "0", "0", false, "2199023255040", "259:0");
        fake.partition("nvme0n1", "nvme0n1p2");
        fake.mapped("dm-0", "root", "CRYPT-LUKS2-1b0c-root", "nvme0n1p2");
        fake.mount("/dev/mapper/root", "btrfs", "rw,compress=zstd:1,ssd,discard=async");
        const DriveInfo drive = fake.drive();
        QCOMPARE(drive.media, Media::Ssd);
        QVERIFY(drive.encrypted);
        // The disk takes TRIM, but LUKS doesn't pass it on, whatever the mount asks.
        QVERIFY(!drive.canTrim);
        QVERIFY(!drive.trimsOnDelete);
        QCOMPARE(verdictFor(drive).level, Level::Deleted);
        QCOMPARE(verdictFor(drive).reason, Reason::CopyOnWrite);
        QVERIFY(!verdictFor(drive).overwrite);
    }

    void btrfsThatTrims() {
        FakeSystem fake;
        fake.disk("nvme0n1", "0", "0", false, "2199023255040");
        fake.mount("/dev/nvme0n1", "btrfs", "rw,discard=async");
        QCOMPARE(verdictFor(fake.drive()).reason, Reason::CopyOnWriteTrimmed);
        QCOMPARE(verdictFor(fake.drive()).level, Level::Cleaned);
        FileTraits snapshotted;
        snapshotted.shared = true;
        QCOMPARE(verdictFor(fake.drive(), snapshotted).level, Level::Deleted);
    }

    void usbDrivesHaveToProveTheySpin() {
        // The kernel calls anything that doesn't answer "rotational".
        FakeSystem stick;
        stick.disk("sdb", "1", "1", true);
        stick.mount("/dev/sdb", "vfat");
        QCOMPARE(stick.drive().media, Media::Flash);
        QCOMPARE(verdictFor(stick.drive()).level, Level::Cleaned);

        FakeSystem silent;
        silent.disk("sdb", "1", "0", true);
        silent.mount("/dev/sdb", "exfat");
        QCOMPARE(silent.drive().media, Media::Unknown);
        QCOMPARE(verdictFor(silent.drive()).reason, Reason::DriveTypeUnknown);
        QCOMPARE(verdictFor(silent.drive()).level, Level::Cleaned);
    }

    void verdictForEachFilesystem_data() {
        QTest::addColumn<QByteArray>("type");
        QTest::addColumn<QByteArray>("options");
        QTest::addColumn<int>("level");
        QTest::addColumn<int>("reason");
        const auto row = [](const char *type, const char *options, Level level, Reason reason) {
            QTest::newRow(qPrintable(QString("%1 %2").arg(type, options)))
                << QByteArray(type) << QByteArray(options) << int(level) << int(reason);
        };
        for (const char *type : {"ext4", "xfs", "ntfs3", "ntfs", "exfat", "vfat"})
            row(type, "rw", Level::Wiped, Reason::OverwrittenInPlace);
        row("ext4", "rw,data=journal", Level::Cleaned, Reason::JournaledData);
        for (const char *type : {"btrfs", "bcachefs", "zfs", "f2fs"})
            row(type, "rw", Level::Deleted, Reason::CopyOnWrite);
        for (const char *type : {"nfs4", "cifs", "fuse.sshfs"}) row(type, "rw", Level::Deleted, Reason::NetworkDrive);
        for (const char *type : {"overlay", "fuse.something", "fuseblk"})
            row(type, "rw", Level::Deleted, Reason::UnknownFilesystem);
        row("tmpfs", "rw", Level::Cleaned, Reason::InMemory);
    }
    void verdictForEachFilesystem() {
        QFETCH(QByteArray, type);
        QFETCH(QByteArray, options);
        QFETCH(int, level);
        QFETCH(int, reason);
        FakeSystem fake;
        fake.disk("sda", "1");
        fake.mount("/dev/sda", type, options, "8:0");
        const Verdict verdict = verdictFor(fake.drive());
        QCOMPARE(int(verdict.level), level);
        QCOMPARE(int(verdict.reason), reason);
        QCOMPARE(verdict.overwrite, level >= int(Level::Cleaned));
    }

    void otherDrives() {
        FakeSystem fake;
        fake.disk("sda", "1");
        fake.disk("sdb", "1", "0", false, "4096", "8:16");
        fake.disk("mmcblk0", "0", "0", false, "0", "179:0");
        fake.disk("vda", "1", "0", false, "0", "254:0");
        fake.disk("loop0", "1", "0", false, "0", "7:0");
        write(QFileInfo(fake.path("/sys/class/block/loop0")).canonicalFilePath() + "/loop/backing_file",
              "/home/x/disk.img\n");
        fake.mapped("dm-2", "thin", "LVM-abc-tpool", "sda");
        fake.mount("/dev/sda", "fuseblk", "rw", "8:0");
        write(fake.path("/run/udev/data/b8:0"), "E:ID_FS_TYPE=ntfs\n");
        fake.mount("/dev/sdb", "ext4");
        fake.mount("/dev/mmcblk0", "ext4", "ro");
        fake.mount("/dev/vda", "ext4");
        fake.mount("/dev/loop0", "ext4");
        fake.mount("/dev/mapper/thin", "ext4");
        QCOMPARE(fake.drive(1).fsType, QString("ntfs"));
        QCOMPARE(verdictFor(fake.drive(1)).level, Level::Wiped);
        QCOMPARE(verdictFor(fake.drive(2)).reason, Reason::ShingledDrive);
        QCOMPARE(verdictFor(fake.drive(3)).reason, Reason::FlashSpareArea);
        QVERIFY(fake.drive(3).readOnly);
        QCOMPARE(verdictFor(fake.drive(4)).reason, Reason::DriveTypeUnknown);
        QCOMPARE(verdictFor(fake.drive(5)).reason, Reason::DriveInAFile);
        QCOMPARE(verdictFor(fake.drive(6)).reason, Reason::LayeredVolume);
    }

    void fileLayoutLowersThePromise() {
        FileTraits compressed, shared, inlined;
        compressed.compressed = shared.shared = inlined.inlined = true;
        QCOMPARE(verdictFor(hardDisk(1), compressed).level, Level::Deleted);
        QVERIFY(!verdictFor(hardDisk(1), compressed).overwrite);
        QCOMPARE(verdictFor(hardDisk(1), shared).level, Level::Deleted);
        QCOMPARE(verdictFor(hardDisk(1), inlined).level, Level::Cleaned);
        QVERIFY(verdictFor(hardDisk(1), inlined).overwrite);
    }

    void attachedDataLowersThePromise() {
        FileTraits attached;
        attached.attributes = true;
        QCOMPARE(verdictFor(hardDisk(1), attached).level, Level::Cleaned);
        QCOMPARE(verdictFor(hardDisk(1), attached).reason, Reason::ExtraData);
        QVERIFY(verdictFor(hardDisk(1), attached).overwrite);

        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/plain", "x"));
        QVERIFY(write(dir.path() + "/marked", "x"));
        if (setxattr(qPrintable(dir.path() + "/marked"), "user.Zone.Identifier", "origin", 6, 0) != 0)
            QSKIP("this filesystem has no user attributes");
        QCOMPARE(scan(dir.path() + "/plain").verdict.level, Level::Wiped);
        QCOMPARE(scan(dir.path() + "/marked").verdict.reason, Reason::ExtraData);
        QCOMPARE(scan(dir.path()).verdict.reason, Reason::ExtraData);
        // Still overwritten and removed, as promised.
        QVERIFY(wipe({scan(dir.path() + "/marked")})[0].complete);
    }

    void mountPointsWithSpaces() {
        QTemporaryDir dir;
        write(dir.path() + "/proc/self/mountinfo", "7 1 0:9 / /run/media/me/My\\040Drive rw - tmpfs none rw\n");
        QCOMPARE(DriveProbe(dir.path()).driveAt("/run/media/me/My Drive").mountId, 7u);
    }

    void theRealMountTable() {
        QTemporaryDir dir;
        const DriveInfo drive = DriveProbe().driveFor(bytes(dir.path()));
        QVERIFY(!drive.mountPoint.isEmpty());
        QVERIFY(!drive.fsType.isEmpty());
    }

    // Scanning

    void blockedPaths_data() {
        QTest::addColumn<QByteArray>("path");
        QTest::addColumn<int>("reason");
        const auto row = [](const char *path, Reason reason) {
            QTest::newRow(path) << QByteArray(path) << int(reason);
        };
        for (const char *path : {"/", "/usr", "/usr/share/x", "/etc/fstab", "/boot/x", "/proc/1", "/sys/x",
                                 "/var/lib/x", "/home", "/tmp", "/run", "/run/lock/x", "/run/media", "/lib64"})
            row(path, Reason::SystemFolder);
        row("/dev/sda", Reason::SpecialFile);
        row("/data/users/me", Reason::HomeFolder);
        row("/data/users", Reason::HoldsHomeFolder);
        row("/data", Reason::HoldsHomeFolder);
        for (const char *path : {"/data/users/me/file", "/data/other", "/tmp/x", "/run/media/me/drive/x", "/mnt/x",
                                 "/usrdata", "/var/tmp/x"})
            row(path, Reason::None);
    }
    void blockedPaths() {
        QFETCH(QByteArray, path);
        QFETCH(int, reason);
        QCOMPARE(int(Scanner("/data/users/me").blockedPath(path)), reason);
    }

    void blockedThingsRefuse() {
        for (const char *path : {"/", "/usr", "/etc/passwd", "/dev/null", "/proc/self", "/usr/../etc", "/tmp/."})
            QVERIFY2(Scanner().scan(path).blocked(), path);
        QTemporaryDir home;
        QVERIFY(QDir(home.path()).mkpath("inside"));
        const Scanner scanner(bytes(home.path()));
        QCOMPARE(scanner.scan(bytes(home.path())).verdict.reason, Reason::HomeFolder);
        QCOMPARE(scanner.scan(bytes(home.path() + "/inside/..")).verdict.reason, Reason::HomeFolder);
        QCOMPARE(scan(home.path() + "/nothing").verdict.reason, Reason::NotFound);
        QCOMPARE(scan("").verdict.reason, Reason::NotFound);

        const QString pipe = home.path() + "/pipe";
        QCOMPARE(mkfifo(qPrintable(pipe), 0600), 0);
        QCOMPARE(scan(pipe).verdict.reason, Reason::SpecialFile);

        // The way to a system folder doesn't matter, but a link to one is only a link.
        QVERIFY(link("/usr", home.path() + "/usr"));
        QCOMPARE(scan(home.path() + "/usr/share").verdict.reason, Reason::SystemFolder);
        QCOMPARE(scan(home.path() + "/usr").verdict.reason, Reason::LinkOnly);
        QCOMPARE(scan(home.path() + "/usr/").verdict.reason, Reason::LinkOnly);
    }

    void readOnlyDriveIsBlocked() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/a", "x"));
        const ScanItem item = scan(dir.path() + "/a", [](quint64 id) {
            DriveInfo drive = hardDisk(id);
            drive.readOnly = true;
            return drive;
        });
        QCOMPARE(item.verdict.reason, Reason::ReadOnlyDrive);
    }

    void countsWhatIsInside() {
        QTemporaryDir dir;
        const QString root = dir.path() + "/folder";
        QVERIFY(write(root + "/a", QByteArray(1000, 'a')));
        QVERIFY(write(root + "/.secret", QByteArray(24, 'b')));
        QVERIFY(write(root + "/.config/deep/c", "c"));
        QVERIFY(link("/usr", root + "/link"));
        QCOMPARE(mkfifo(qPrintable(root + "/pipe"), 0600), 0);
        const ScanItem item = scan(root);
        QCOMPARE(item.verdict.level, Level::Wiped);
        QCOMPARE(item.files, 4);
        QCOMPARE(item.folders, 3);
        QCOMPARE(item.bytes, 1025);
        QCOMPARE(item.hidden, 2);
        QCOMPARE(item.links, 1);
        QCOMPARE(item.skipped, 1);
        QCOMPARE(item.skippedPaths[0].second, Reason::SpecialFile);
        QVERIFY(item.hiddenPaths.contains(bytes(root + "/.secret")));
    }

    void hardLinksAreCountedOnlyElsewhere() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/in/a", "x"));
        QCOMPARE(::link(qPrintable(dir.path() + "/in/a"), qPrintable(dir.path() + "/in/b")), 0);
        QCOMPARE(scan(dir.path() + "/in").namesElsewhere, 0);
        QCOMPARE(::link(qPrintable(dir.path() + "/in/a"), qPrintable(dir.path() + "/outside")), 0);
        QCOMPARE(scan(dir.path() + "/in").namesElsewhere, 1);
        QCOMPARE(scan(dir.path() + "/in/a").namesElsewhere, 2);
    }

    void openFilesAreNoticed() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/in/log", "x"));
        QProcess program;
        program.setStandardInputFile(dir.path() + "/in/log");
        program.start("sleep", {"30"});
        QVERIFY(program.waitForStarted());
        QTRY_COMPARE(scan(dir.path() + "/in").openIn, QStringList{"sleep"});
        program.kill();
        program.waitForFinished();
        QVERIFY(scan(dir.path() + "/in").openIn.isEmpty());
    }

    void scanningChangesNothing() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/in/a", "contents"));
        struct stat before{}, after{};
        QCOMPARE(stat(qPrintable(dir.path() + "/in/a"), &before), 0);
        scan(dir.path() + "/in");
        QCOMPARE(stat(qPrintable(dir.path() + "/in/a"), &after), 0);
        QCOMPARE(after.st_ctim.tv_nsec, before.st_ctim.tv_nsec);
        QCOMPARE(readAll(dir.path() + "/in/a"), QByteArray("contents"));
    }

    // The check command

    void checkSpeaksJson() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/a", "contents"));
        QProcess check;
        check.start(APP_BINARY, {"check", dir.path() + "/a", "/usr", "--json"});
        QVERIFY(check.waitForFinished());
        QCOMPARE(check.exitCode(), 1);
        const QJsonObject answer = QJsonDocument::fromJson(check.readAllStandardOutput()).object();
        QCOMPARE(answer["blocked"].toInt(), 1);
        QCOMPARE(answer["items"][0]["bytes"].toInt(), 8);
        QCOMPARE(answer["items"][1]["verdict"].toString(), QString("blocked"));
        QCOMPARE(answer["items"][1]["reason"].toString(), QString("system-folder"));
        QCOMPARE(readAll(dir.path() + "/a"), QByteArray("contents"));

        check.start(APP_BINARY, {"check", dir.path() + "/a"});
        QVERIFY(check.waitForFinished());
        QCOMPARE(check.exitCode(), 0);
        check.start(APP_BINARY, {"check"});
        QVERIFY(check.waitForFinished());
        QCOMPARE(check.exitCode(), 1);
        QVERIFY(check.readAllStandardError().contains("Usage"));
    }

    // Wiping

    void wipesFilesOfEverySize_data() {
        QTest::addColumn<int>("size");
        for (const int size : {0, 1, 511, 4096, 4097, 4 << 20, (4 << 20) + 1, (70 << 20) + 13})
            QTest::newRow(qPrintable(QString::number(size))) << size;
    }
    void wipesFilesOfEverySize() {
        QFETCH(int, size);
        QTemporaryDir dir;
        const QString path = dir.path() + "/file";
        QVERIFY(write(path, QByteArray(size, 'm')));
        // An open file shows what became of the contents after the name is gone.
        const int witness = open(qPrintable(path), O_RDONLY);
        QVERIFY(witness >= 0);

        qint64 end = 0;
        bool random = true;
        WipeOptions options;
        options.write = [&](int fd, const void *data, size_t count, off_t at) {
            random &= at == end && (count < 64 || memcmp(data, static_cast<const char *>(data) + 32, 32) != 0);
            end = at + off_t(count);
            return pwrite(fd, data, count, at);
        };
        const ScanItem item = scan(path);
        const auto results = wipe({item}, options);
        QVERIFY(results[0].complete);
        QCOMPARE(results[0].level, Level::Wiped);
        QCOMPARE(results[0].removed, 1);
        QVERIFY(random);
        QVERIFY(end >= size);
        QVERIFY(size == 0 || end % 4096 == 0);
        struct stat info{};
        QCOMPARE(fstat(witness, &info), 0);
        close(witness);
        QCOMPARE(info.st_size, 0);
        QCOMPARE(info.st_nlink, 0u);
        QVERIFY(QDir(dir.path()).isEmpty(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot));
    }

    void overwritesBeforeTruncating() {
        QTemporaryDir dir;
        const QString path = dir.path() + "/file";
        QVERIFY(write(path, QByteArray(10000, 'm')));
        WipeOptions options;
        QByteArray onDisk;
        options.read = [&](int fd, void *data, size_t count, off_t at) {
            onDisk = readAll(path);
            return pread(fd, data, count, at);
        };
        QVERIFY(wipe({scan(path)}, options)[0].complete);
        QVERIFY(onDisk.size() >= 10000);
        QVERIFY(!onDisk.contains("mmmm"));
    }

    void sparseFilesAreNotFilledIn() {
        QTemporaryDir dir;
        const QString path = dir.path() + "/sparse";
        QVERIFY(write(path, "start"));
        QCOMPARE(truncate(qPrintable(path), 1LL << 40), 0);
        const ScanItem item = scan(path);
        QCOMPARE(item.bytes, 1LL << 40);
        QVERIFY(item.work > 0 && item.work < 1 << 20);
        QVERIFY(wipe({item})[0].complete);
        QVERIFY(!QFile::exists(path));
    }

    void wipesATreeWithOddNames() {
        QTemporaryDir dir;
        const QByteArray root = bytes(dir.path()) + "/tree";
        QCOMPARE(mkdir(root.constData(), 0700), 0);
        for (const QByteArray &name :
             {QByteArray("new\nline"), QByteArray("bad\xff\xfe utf8"), QByteArray(" space "), QByteArray("-rf"),
              QByteArray("$(touch x);'\""), QByteArray(255, 'n'), QByteArray(".hidden")}) {
            const int fd = open((root + "/" + name).constData(), O_WRONLY | O_CREAT, 0600);
            QVERIFY2(fd >= 0, name.constData());
            QCOMPARE(::write(fd, "data", 4), 4);
            close(fd);
        }
        QVERIFY(QDir(dir.path()).mkpath("tree/a/b/c/empty"));
        const auto results = wipe({scan(dir.path() + "/tree")});
        QVERIFY2(results[0].complete, results[0].problems.isEmpty() ? "" : results[0].problems[0].path.constData());
        QCOMPARE(results[0].removed, 7);
        QVERIFY(!QFile::exists(dir.path() + "/tree"));
    }

    void linksGoAndTheirTargetsStay() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/target/file", "safe"));
        QVERIFY(link(dir.path() + "/target/file", dir.path() + "/tree/to-file"));
        QVERIFY(link(dir.path() + "/target", dir.path() + "/tree/to-folder"));
        QVERIFY(link(dir.path() + "/target", dir.path() + "/alone"));
        QVERIFY(link(dir.path() + "/nowhere", dir.path() + "/tree/broken"));
        for (const ItemResult &result : wipe({scan(dir.path() + "/tree"), scan(dir.path() + "/alone")}))
            QVERIFY(result.complete);
        QVERIFY(!QFileInfo(dir.path() + "/alone").isSymLink());
        QVERIFY(!QFile::exists(dir.path() + "/tree"));
        QCOMPARE(readAll(dir.path() + "/target/file"), QByteArray("safe"));
    }

    void bothNamesOfAHardLinkGo() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/in/a", "contents"));
        QCOMPARE(::link(qPrintable(dir.path() + "/in/a"), qPrintable(dir.path() + "/in/b")), 0);
        QCOMPARE(::link(qPrintable(dir.path() + "/in/a"), qPrintable(dir.path() + "/outside")), 0);
        const auto results = wipe({scan(dir.path() + "/in")});
        QVERIFY(results[0].complete);
        QCOMPARE(results[0].removed, 2);
        QCOMPARE(readAll(dir.path() + "/outside"), QByteArray());
    }

    void readOnlyItemsNeedPermission() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/in/locked", "contents"));
        QVERIFY(write(dir.path() + "/in/folder/inner", "contents"));
        QVERIFY(write(dir.path() + "/in/free", "contents"));
        QCOMPARE(chmod(qPrintable(dir.path() + "/in/locked"), 0400), 0);
        QCOMPARE(chmod(qPrintable(dir.path() + "/in/folder"), 0500), 0);
        ScanItem item = scan(dir.path() + "/in");
        QCOMPARE(item.readOnly, 2);
        auto results = wipe({item});
        QVERIFY(!results[0].complete);
        QCOMPARE(results[0].removed, 1);
        QCOMPARE(results[0].problemCount, 2);
        QCOMPARE(results[0].problems[0].reason, Reason::ReadOnlyKept);
        QCOMPARE(readAll(dir.path() + "/in/locked"), QByteArray("contents"));
        QCOMPARE(readAll(dir.path() + "/in/folder/inner"), QByteArray("contents"));

        WipeOptions options;
        options.clearReadOnly = true;
        results = wipe({scan(dir.path() + "/in")}, options);
        QVERIFY(results[0].complete);
        QVERIFY(!QFile::exists(dir.path() + "/in"));
    }

    void aSwappedFileIsRefused() {
        QTemporaryDir dir;
        const QString path = dir.path() + "/file";
        QVERIFY(write(path, "reviewed"));
        const ScanItem item = scan(path);
        QVERIFY(QFile::remove(path));
        QVERIFY(write(path, "another"));
        auto results = wipe({item});
        QVERIFY(!results[0].complete);
        QCOMPARE(results[0].problems[0].reason, Reason::ChangedSinceReview);
        QCOMPARE(results[0].problems[0].state, Problem::State::Untouched);
        QCOMPARE(readAll(path), QByteArray("another"));

        // Or for a link to something else.
        QVERIFY(QFile::remove(path));
        QVERIFY(write(dir.path() + "/precious", "precious"));
        QVERIFY(link(dir.path() + "/precious", path));
        QCOMPARE(wipe({item})[0].problems[0].reason, Reason::ChangedSinceReview);
        QCOMPARE(readAll(dir.path() + "/precious"), QByteArray("precious"));
    }

    void aSwappedFolderIsRefused() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/tree/sub/file", "reviewed"));
        QVERIFY(write(dir.path() + "/other/file", "other"));
        const ScanItem item = scan(dir.path() + "/tree");
        QVERIFY(QDir().rename(dir.path() + "/tree/sub", dir.path() + "/moved"));
        QVERIFY(link(dir.path() + "/other", dir.path() + "/tree/sub"));
        QVERIFY(!wipe({item})[0].complete);
        QCOMPARE(readAll(dir.path() + "/other/file"), QByteArray("other"));
        QCOMPARE(readAll(dir.path() + "/moved/file"), QByteArray("reviewed"));
    }

    void withoutInodesTheSizeAndTimeHaveToMatch() {
        const DriveSource fat = [](quint64 id) {
            DriveInfo drive = hardDisk(id);
            drive.fsType = "vfat";
            return drive;
        };
        WipeOptions options;
        options.drives = fat;
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/a", "reviewed"));
        ScanItem item = scan(dir.path() + "/a", fat);
        QFile file(dir.path() + "/a");
        QVERIFY(file.open(QIODevice::Append) && file.write("more") == 4);
        file.close();
        QCOMPARE(wipe({item}, options)[0].problems[0].reason, Reason::ChangedSinceReview);
        item = scan(dir.path() + "/a", fat);
        item.root.inode += 1; // FAT hands out a new number whenever it likes.
        QVERIFY(wipe({item}, options)[0].complete);
    }

    void newFilesInsideAreKept() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/tree/old", "old"));
        const ScanItem item = scan(dir.path() + "/tree");
        QVERIFY(write(dir.path() + "/tree/new", "new"));
        const auto results = wipe({item});
        QVERIFY(!results[0].complete);
        QCOMPARE(results[0].removed, 1);
        QCOMPARE(results[0].problems[0].reason, Reason::NewFilesInside);
        QCOMPARE(readAll(dir.path() + "/tree/new"), QByteArray("new"));
        QVERIFY(!QFile::exists(dir.path() + "/tree/old"));
    }

    void aDifferentDriveIsRefused() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/a", "x"));
        WipeOptions options;
        options.drives = copyOnWrite;
        const auto results = wipe({scan(dir.path() + "/a")}, options);
        QCOMPARE(results[0].problems[0].reason, Reason::ChangedSinceReview);
        QVERIFY(QFile::exists(dir.path() + "/a"));
    }

    void copyOnWriteIsOnlyDeleted() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/a", "x"));
        const ScanItem item = scan(dir.path() + "/a", copyOnWrite);
        QCOMPARE(item.verdict.level, Level::Deleted);
        QCOMPARE(item.work, 0);
        WipeOptions options;
        options.drives = copyOnWrite;
        options.write = [](int, const void *, size_t, off_t) -> ssize_t { qFatal("wrote to a copy-on-write file"); };
        const auto results = wipe({item}, options);
        QVERIFY(results[0].complete);
        QCOMPARE(results[0].level, Level::Deleted);
    }

    void networkFilesAreOnlyDeleted() {
        const DriveSource network = [](quint64 id) {
            DriveInfo drive = hardDisk(id);
            drive.fsType = "nfs4";
            drive.kind = FsKind::Network;
            return drive;
        };
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/a", "x"));
        QCOMPARE(::link(qPrintable(dir.path() + "/a"), qPrintable(dir.path() + "/b")), 0);
        WipeOptions options;
        options.drives = network;
        QVERIFY(wipe({scan(dir.path() + "/a", network)}, options)[0].complete);
        QVERIFY(!QFile::exists(dir.path() + "/a"));
        QCOMPARE(readAll(dir.path() + "/b"), QByteArray("x"));
    }

    void aFailingDriveKeepsTheFile() {
        QTemporaryDir dir;
        const QString path = dir.path() + "/file";
        QVERIFY(write(path, QByteArray(9 << 20, 'm')));
        WipeOptions options;
        options.write = [](int, const void *, size_t, off_t) -> ssize_t {
            errno = EIO;
            return -1;
        };
        auto results = wipe({scan(path)}, options);
        QCOMPARE(results[0].problems[0].state, Problem::State::Untouched);
        QCOMPARE(results[0].problems[0].error, EIO);
        QCOMPARE(readAll(path), QByteArray(9 << 20, 'm'));

        options.write = [](int fd, const void *data, size_t count, off_t at) -> ssize_t {
            if (at > 0) {
                errno = EIO;
                return -1;
            }
            return pwrite(fd, data, count, at);
        };
        results = wipe({scan(path)}, options);
        QVERIFY(!results[0].complete);
        QCOMPARE(results[0].problems[0].state, Problem::State::PartlyOverwritten);
        QVERIFY(QFile::exists(path));
    }

    void aDriveThatLiesIsCaught() {
        QTemporaryDir dir;
        const QString path = dir.path() + "/file";
        QVERIFY(write(path, "contents"));
        WipeOptions options;
        options.write = [](int, const void *, size_t count, off_t) { return ssize_t(count); };
        options.read = [](int, void *data, size_t count, off_t) {
            memset(data, 'm', count);
            return ssize_t(count);
        };
        const auto results = wipe({scan(path)}, options);
        QCOMPARE(results[0].problems[0].reason, Reason::VerifyFailed);
        QVERIFY(QFile::exists(path));
    }

    void shortAndInterruptedWritesFinish() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/file", QByteArray(20000, 'm')));
        int calls = 0;
        WipeOptions options;
        options.write = [&](int fd, const void *data, size_t count, off_t at) -> ssize_t {
            if (++calls % 3 == 0) {
                errno = EINTR;
                return -1;
            }
            return pwrite(fd, data, qMin<size_t>(count, 777), at);
        };
        QVERIFY(wipe({scan(dir.path() + "/file")}, options)[0].complete);
    }

    void stoppingHalfwayTellsWhatHappened() {
        QTemporaryDir dir;
        for (const char *name : {"a", "b", "c"}) QVERIFY(write(dir.path() + "/tree/" + name, QByteArray(9 << 20, 'm')));
        QVERIFY(write(dir.path() + "/later", "later"));
        Wiper *wiper = nullptr;
        int writes = 0;
        WipeOptions options;
        options.drives = hardDisk;
        options.write = [&](int fd, const void *data, size_t count, off_t at) {
            if (++writes == 4) // Three for the first file, then into the second.
                wiper->stop();
            return pwrite(fd, data, count, at);
        };
        Wiper engine(options);
        wiper = &engine;
        const auto results = engine.run({scan(dir.path() + "/tree"), scan(dir.path() + "/later")});
        QVERIFY(results[0].stopped && !results[0].complete);
        QCOMPARE(results[0].removed, 1);
        QCOMPARE(results[0].expected, 3);
        QCOMPARE(results[0].problemCount, 1);
        QCOMPARE(results[0].problems[0].path, bytes(dir.path() + "/tree/b"));
        QCOMPARE(results[0].problems[0].state, Problem::State::PartlyOverwritten);
        QVERIFY(!QFile::exists(dir.path() + "/tree/a"));
        QCOMPARE(readAll(dir.path() + "/tree/c"), QByteArray(9 << 20, 'm'));
        QVERIFY(results[1].stopped);
        QCOMPARE(readAll(dir.path() + "/later"), QByteArray("later"));
    }

    void progressReachesTheEnd() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/tree/a", QByteArray(5 << 20, 'm')));
        QVERIFY(write(dir.path() + "/tree/b", "small"));
        WipeOptions options;
        options.drives = hardDisk;
        Wiper engine(options);
        WipeProgress last;
        engine.onProgress = [&](const WipeProgress &progress) { last = progress; };
        engine.run({scan(dir.path() + "/tree")});
        QVERIFY(last.bytesTotal > 10 << 20);
        QCOMPARE(last.bytesDone, last.bytesTotal);
        QCOMPARE(last.filesDone, 2);
    }

    void blockedItemsAreLeftAlone() {
        // A home folder of its own, so that a mistake here can't reach a real one.
        QTemporaryDir home;
        QVERIFY(write(home.path() + "/precious", "precious"));
        const ScanItem item = Scanner(bytes(home.path()), hardDisk).scan(bytes(home.path()));
        QVERIFY(item.blocked());
        const auto results = wipe({item});
        QCOMPARE(results.size(), 1);
        QVERIFY(!results[0].complete);
        QCOMPARE(readAll(home.path() + "/precious"), QByteArray("precious"));
    }
};

QTEST_GUILESS_MAIN(EngineTests)
#include "engine_tests.moc"
