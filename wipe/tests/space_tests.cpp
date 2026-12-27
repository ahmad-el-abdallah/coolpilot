// The free-space wipe, on a tiny in-memory drive made inside a private
// namespace. Nothing here can reach a real drive: the namespace has its own
// mounts, and goes away with the process.

#include "freespace.h"

#include <QDir>
#include <QFile>
#include <QSet>
#include <QTemporaryDir>
#include <QtTest>

#include <cerrno>
#include <fcntl.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return QDir().mkpath(QFileInfo(path).path()) && file.open(QIODevice::WriteOnly) &&
           file.write(contents) == contents.size();
}

qint64 freeBytes(const QString &path) {
    struct statvfs volume{};
    return statvfs(qPrintable(path), &volume) == 0 ? qint64(volume.f_bavail) * qint64(volume.f_frsize) : -1;
}

// A drive of this many megabytes, mounted on a temporary folder.
struct SmallDrive {
    QTemporaryDir dir;
    bool mounted = false;

    explicit SmallDrive(int megabytes) {
        mounted = dir.isValid() && mount("tmpfs", qPrintable(dir.path()), "tmpfs", 0,
                                         qPrintable(QString("size=%1m").arg(megabytes))) == 0;
    }
    ~SmallDrive() {
        if (mounted) umount2(qPrintable(dir.path()), MNT_DETACH);
    }
    QByteArray path() const { return dir.path().toUtf8(); }
    QStringList entries() const {
        return QDir(dir.path()).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot);
    }
};

FreeSpaceOptions on(const SmallDrive &drive) {
    FreeSpaceOptions options;
    options.folder = drive.path();
    options.fileSize = 4 << 20;
    return options;
}

} // namespace

class SpaceTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        SmallDrive drive(4);
        QVERIFY2(drive.mounted, "needs unprivileged user namespaces, which `unshare -Urm` uses");
    }

    void fillsTheDriveAndGivesItBack() {
        SmallDrive drive(24);
        QVERIFY(drive.mounted);
        QVERIFY(write(drive.dir.path() + "/mine", "mine"));
        const qint64 before = freeBytes(drive.dir.path());

        qint64 reported = 0;
        FreeSpaceWiper wiper(on(drive));
        wiper.onProgress = [&](const WipeProgress &progress) { reported = progress.bytesDone; };
        const FreeSpaceResult result = wiper.run();
        QCOMPARE(int(result.end), int(FreeSpaceResult::End::Full));
        QVERIFY(result.cleaned);
        QVERIFY(result.leftover.isEmpty());
        // All of it, to the last page.
        QVERIFY2(result.written >= before - 8192 && result.written <= before,
                 qPrintable(QString::number(result.written)));
        QCOMPARE(reported, result.written);
        QCOMPARE(freeBytes(drive.dir.path()), before);
        QCOMPARE(drive.entries(), QStringList{"mine"});
    }

    void writesRandomDataInManyFiles() {
        SmallDrive drive(24);
        QVERIFY(drive.mounted);
        QSet<QByteArray> chunks;
        bool varied = true;
        QSet<QByteArray> files;
        FreeSpaceOptions options = on(drive);
        options.write = [&](int fd, const void *data, size_t size, off_t at) {
            const QByteArray chunk(static_cast<const char *>(data), int(qMin<size_t>(size, 4096)));
            // Not zeros, and not the same text twice: it can't be compressed or deduplicated.
            varied &= QSet<char>(chunk.begin(), chunk.end()).size() > 200 && !chunks.contains(chunk);
            chunks.insert(chunk);
            files.insert(QByteArray::number(qulonglong(fd)));
            return pwrite(fd, data, size, at);
        };
        const FreeSpaceResult result = FreeSpaceWiper(options).run();
        QCOMPARE(int(result.end), int(FreeSpaceResult::End::Full));
        QVERIFY(varied);
        QVERIFY(chunks.size() >= 5);
    }

    void aReserveStaysFree() {
        SmallDrive drive(24);
        QVERIFY(drive.mounted);
        FreeSpaceOptions options = on(drive);
        options.reserve = 8 << 20;
        const qint64 before = freeBytes(drive.dir.path());
        const FreeSpaceResult result = FreeSpaceWiper(options).run();
        QCOMPARE(int(result.end), int(FreeSpaceResult::End::Reserve));
        QVERIFY(result.cleaned);
        // It stops at the reserve and gives everything back.
        QVERIFY(result.written >= before - (8 << 20) - (8 << 20));
        QVERIFY(result.written < before - (4 << 20));
        QCOMPARE(freeBytes(drive.dir.path()), before);
        QVERIFY(drive.entries().isEmpty());
    }

    void lessFreeThanTheReserveWritesNothing() {
        SmallDrive drive(8);
        QVERIFY(drive.mounted);
        FreeSpaceOptions options = on(drive);
        options.reserve = 64 << 20;
        const FreeSpaceResult result = FreeSpaceWiper(options).run();
        QCOMPARE(int(result.end), int(FreeSpaceResult::End::Reserve));
        QCOMPARE(result.written, 0);
        QVERIFY(drive.entries().isEmpty());
    }

    void stoppingCleansUp() {
        SmallDrive drive(24);
        QVERIFY(drive.mounted);
        const qint64 before = freeBytes(drive.dir.path());
        FreeSpaceWiper *wiper = nullptr;
        int writes = 0;
        FreeSpaceOptions options = on(drive);
        options.write = [&](int fd, const void *data, size_t size, off_t at) {
            if (++writes == 3) wiper->stop();
            return pwrite(fd, data, size, at);
        };
        FreeSpaceWiper engine(options);
        wiper = &engine;
        const FreeSpaceResult result = engine.run();
        QCOMPARE(int(result.end), int(FreeSpaceResult::End::Stopped));
        QVERIFY(result.cleaned);
        QVERIFY(result.written >= 8 << 20 && result.written < 16 << 20);
        QCOMPARE(freeBytes(drive.dir.path()), before);
        QVERIFY(drive.entries().isEmpty());
    }

    void aFailingDriveIsReportedAndCleaned() {
        SmallDrive drive(24);
        QVERIFY(drive.mounted);
        const qint64 before = freeBytes(drive.dir.path());
        int writes = 0;
        FreeSpaceOptions options = on(drive);
        options.write = [&](int fd, const void *data, size_t size, off_t at) -> ssize_t {
            if (++writes == 4) {
                errno = EIO;
                return -1;
            }
            return pwrite(fd, data, size, at);
        };
        const FreeSpaceResult result = FreeSpaceWiper(options).run();
        QCOMPARE(int(result.end), int(FreeSpaceResult::End::Failed));
        QCOMPARE(result.error, EIO);
        QVERIFY(result.cleaned);
        QCOMPARE(freeBytes(drive.dir.path()), before);
        QVERIFY(drive.entries().isEmpty());
    }

    void shortAndInterruptedWritesFinish() {
        SmallDrive drive(12);
        QVERIFY(drive.mounted);
        int calls = 0;
        FreeSpaceOptions options = on(drive);
        options.write = [&](int fd, const void *data, size_t size, off_t at) -> ssize_t {
            if (++calls % 3 == 0) {
                errno = EINTR;
                return -1;
            }
            return pwrite(fd, data, qMin<size_t>(size, 100000), at);
        };
        QCOMPARE(int(FreeSpaceWiper(options).run().end), int(FreeSpaceResult::End::Full));
    }

    void aFileThatIsAsBigAsItGetsMovesOn() {
        SmallDrive drive(12);
        QVERIFY(drive.mounted);
        qint64 big = 0;
        FreeSpaceOptions options = on(drive);
        options.write = [&](int fd, const void *data, size_t size, off_t at) -> ssize_t {
            if (at >= (8 << 20)) {
                errno = EFBIG;
                return -1;
            }
            big = qMax<qint64>(big, at + qint64(size));
            return pwrite(fd, data, size, at);
        };
        const FreeSpaceResult result = FreeSpaceWiper(options).run();
        QCOMPARE(int(result.end), int(FreeSpaceResult::End::Full));
        // Files of 8 MB each, one after another, until the 12 MB were full.
        QVERIFY(result.written > 8 << 20);
    }

    void aLowFilesystemStopsIt() {
        SmallDrive drive(24);
        QVERIFY(drive.mounted);
        int asked = 0;
        FreeSpaceOptions options = on(drive);
        options.metadataLow = [&] { return ++asked >= 2; };
        const FreeSpaceResult result = FreeSpaceWiper(options).run();
        QCOMPARE(int(result.end), int(FreeSpaceResult::End::MetadataLow));
        QVERIFY(result.cleaned);
        QVERIFY(drive.entries().isEmpty());
    }

    void aFolderThatCantBeUsedIsReported() {
        FreeSpaceOptions options;
        options.folder = "/nonexistent/folder";
        const FreeSpaceResult result = FreeSpaceWiper(options).run();
        QCOMPARE(int(result.end), int(FreeSpaceResult::End::Failed));
        QCOMPARE(result.error, ENOENT);
    }

    void aFullDriveIsStillFull() {
        // Nothing to write is a result too, not an error.
        SmallDrive drive(8);
        QVERIFY(drive.mounted);
        QVERIFY(FreeSpaceWiper(on(drive)).run().written > 0);
        const FreeSpaceResult second = FreeSpaceWiper(on(drive)).run();
        QCOMPARE(int(second.end), int(FreeSpaceResult::End::Full));
        QVERIFY(second.cleaned);
    }

    void leftoversAreFoundAndRemoved() {
        SmallDrive drive(24);
        QVERIFY(drive.mounted);
        const QString mine = drive.dir.path() + "/" + leftoverPrefix + "abc12345";
        QVERIFY(write(mine + "/fill-00000", QByteArray(100000, 'x')));
        QVERIFY(write(mine + "/fill-00001", QByteArray(100000, 'x')));
        QVERIFY(write(drive.dir.path() + "/documents/a", "precious"));
        QVERIFY(QDir().mkpath(drive.dir.path() + "/" + leftoverPrefix));
        QVERIFY(write(drive.dir.path() + "/not-a-folder" + leftoverPrefix, "x"));

        const QVector<Leftover> found = findLeftovers({drive.path(), drive.path(), "/nonexistent"});
        QCOMPARE(found.size(), 1);
        QCOMPARE(found[0].path, mine.toUtf8());
        QCOMPARE(found[0].files, 2);
        QVERIFY(found[0].bytes >= 200000);

        // Only what this app made: not an ordinary folder, and not one with a folder inside.
        int error = 0;
        QVERIFY(!removeLeftover(drive.path() + "/documents", &error));
        QCOMPARE(error, EINVAL);
        QVERIFY(QFile::exists(drive.dir.path() + "/documents/a"));
        QVERIFY(QDir().mkpath(mine + "/sub"));
        QVERIFY(!removeLeftover(mine.toUtf8(), &error));
        QCOMPARE(error, ENOTEMPTY);
        QVERIFY(QDir(mine + "/sub").removeRecursively() || QDir().rmdir(mine + "/sub"));
        QVERIFY(removeLeftover(mine.toUtf8()));
        QVERIFY(!QFile::exists(mine));
        QVERIFY(QFile::exists(drive.dir.path() + "/documents/a"));
    }

    void aLinkIsNotFollowedWhenRemoving() {
        SmallDrive drive(8);
        QVERIFY(drive.mounted);
        const QString mine = drive.dir.path() + "/" + leftoverPrefix + "abc12345";
        QVERIFY(write(drive.dir.path() + "/precious", "precious"));
        QVERIFY(QDir().mkpath(mine));
        QCOMPARE(symlink(qPrintable(drive.dir.path() + "/precious"), qPrintable(mine + "/fill-00000")), 0);
        QVERIFY(removeLeftover(mine.toUtf8()));
        QVERIFY(QFile::exists(drive.dir.path() + "/precious"));

        // And a link in place of the folder is no folder of ours.
        QCOMPARE(symlink(qPrintable(drive.dir.path()), qPrintable(mine)), 0);
        QVERIFY(!removeLeftover(mine.toUtf8()));
        QVERIFY(QFile::exists(drive.dir.path() + "/precious"));
        QVERIFY(findLeftovers({drive.path()}).isEmpty());
    }
};

// Run again inside a namespace of its own, where mounting a tiny drive is allowed.
int main(int argc, char *argv[]) {
    if (!qEnvironmentVariableIsSet("OMO_TEST_NAMESPACE")) {
        setenv("OMO_TEST_NAMESPACE", "1", 1);
        QVector<char *> arguments{const_cast<char *>("unshare"), const_cast<char *>("-Urm"), argv[0]};
        for (int i = 1; i < argc; ++i) arguments << argv[i];
        arguments << nullptr;
        execvp("unshare", arguments.data());
        perror("unshare");
        return 1;
    }
    QCoreApplication app(argc, argv);
    SpaceTests tests;
    return QTest::qExec(&tests, argc, argv);
}

#include "space_tests.moc"
