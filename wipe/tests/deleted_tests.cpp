#include "deletedscan.h"
#include "noise.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QTemporaryDir>
#include <QtTest>

namespace {

bool write(const QString &path, const QByteArray &contents, bool executable = false) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(contents) != contents.size()) return false;
    if (executable) file.setPermissions(file.permissions() | QFile::ExeOwner);
    return true;
}

// What a file looks like after CoolPilot wrote over it: noise with a tag at every 4 KiB.
QByteArray wiped(int size, quint64 firstOffset = 0) {
    const Noise noise;
    QByteArray bytes((size + 7) / 8 * 8, '\0');
    noise.fill(reinterpret_cast<quint64 *>(bytes.data()), bytes.size() / 8, 7, firstOffset);
    bytes.resize(size);
    return bytes;
}

// Stand-ins for fls and icat: the listing is a file, and icat prints the file named after the inode.
struct FakeTools {
    QTemporaryDir dir;
    QString image;
    DeletedScanOptions options;

    FakeTools() {
        image = dir.path() + "/disk.img";
        write(image, "not really a disk");
        write(dir.path() + "/fls", "#!/bin/sh\ncat '" + dir.path().toUtf8() + "/listing'\n", true);
        write(dir.path() + "/icat", "#!/bin/sh\ncat '" + dir.path().toUtf8() + "/data-'\"$3\" 2>/dev/null\n", true);
        options.fls = dir.path() + "/fls";
        options.icat = dir.path() + "/icat";
    }
    void listing(const QByteArray &lines) { write(dir.path() + "/listing", lines); }
    void data(const QString &inode, const QByteArray &bytes) { write(dir.path() + "/data-" + inode, bytes); }
    DeletedScanResult scan() { return scanDeleted(image.toUtf8(), options); }
};

QByteArray line(const QString &name, const QString &inode, qint64 size, const QString &mode = "r/rrw-r--r--") {
    return "0|" + name.toUtf8() + " (deleted)|" + inode.toUtf8() + "|" + mode.toUtf8() + "|1000|1000|" +
           QByteArray::number(size) + "|1|1|1|1\n";
}

} // namespace

class DeletedTests : public QObject {
    Q_OBJECT

private slots:
    void theTagSitsAtEveryBlockOfTheFileOffset() {
        const QByteArray bytes = wiped(3 * 4096 + 100);
        for (int block = 0; block < 4; ++block)
            QVERIFY2(hasWipeTag(bytes.constData() + block * 4096), qPrintable(QString::number(block)));
        // Not tagged anywhere else, and not by chance.
        QVERIFY(!hasWipeTag(bytes.constData() + 8));
        QVERIFY(!hasWipeTag("COOLWIPE\0\0\0\0\0\0\0\0"));
        QVERIFY(!hasWipeTag(QByteArray(16, 'x').constData()));
        // A chunk that starts part-way through a block continues the same pattern.
        const QByteArray later = wiped(4096, 4096 * 5);
        QVERIFY(hasWipeTag(later.constData()));
        const QByteArray middle = wiped(8192, 4096 * 5 + 2048);
        QVERIFY(!hasWipeTag(middle.constData()));
        QVERIFY(hasWipeTag(middle.constData() + 2048));
    }

    void statesFollowTheTags() {
        FakeTools tools;
        tools.listing(line("/a/intact.txt", "10", 20000) + line("/a/gone.bin", "11", 20000) +
                      line("/a/mixed.bin", "12", 20000) + line("/a/zeros.bin", "13", 20000) +
                      line("/a/tiny.txt", "14", 9));
        tools.data("10", QByteArray(20000, 'x'));
        tools.data("11", wiped(20000));
        QByteArray mixed = wiped(20000);
        mixed.replace(4096, 16, QByteArray(16, 'y')); // one block is not ours
        tools.data("12", mixed);
        tools.data("13", QByteArray(20000, '\0'));
        tools.data("14", "tiny text");
        const DeletedScanResult result = tools.scan();
        QCOMPARE(result.error, QString());
        QCOMPARE(result.total, 5);
        QCOMPARE(result.files.size(), 5);
        QCOMPARE(DeletedFile::stateId(result.files[0].state), QString("recoverable"));
        QCOMPARE(result.files[0].name, QString("/a/intact.txt"));
        QCOMPARE(DeletedFile::stateId(result.files[1].state), QString("wiped"));
        QCOMPARE(DeletedFile::stateId(result.files[2].state), QString("partly"));
        QCOMPARE(DeletedFile::stateId(result.files[3].state), QString("unreadable"));
        QCOMPARE(DeletedFile::stateId(result.files[4].state), QString("unknown"));
        QCOMPARE(result.recoverable, 1);
        QCOMPARE(result.wiped, 1);
        QCOMPARE(result.partly, 1);
        QCOMPARE(result.unreadable, 1);
        QCOMPARE(result.unknown, 1);
        const QJsonObject json = toJson(result);
        QCOMPARE(json["files"].toArray().size(), 5);
        QCOMPARE(json["files"][1]["state"].toString(), QString("wiped"));
    }

    void onlyRealDeletedFilesAreListed() {
        FakeTools tools;
        tools.listing(line("/folder", "20", 4096, "d/drwxr-xr-x") + line("/empty", "21", 0) +
                      line("/.coolpilot-wipe-free-abc123/fill-00000", "22", 5000000) +
                      line("/$OrphanFiles/x", "23", 100).replace("(deleted)", "(deleted-realloc)") +
                      line("/ok.txt", "24", 5000) + "garbage line\n" + line("/bad", "x; rm -rf /", 100));
        tools.data("24", QByteArray(5000, 'k'));
        const DeletedScanResult result = tools.scan();
        QCOMPARE(result.total, 1);
        QCOMPARE(result.files.size(), 1);
        QCOMPARE(result.files[0].name, QString("/ok.txt"));
    }

    void theLimitCountsTheRest() {
        FakeTools tools;
        QByteArray lines;
        for (int i = 0; i < 7; ++i) {
            lines += line(QString("/f%1").arg(i), QString::number(100 + i), 5000);
            tools.data(QString::number(100 + i), QByteArray(5000, 'z'));
        }
        tools.listing(lines);
        tools.options.limit = 3;
        const DeletedScanResult result = tools.scan();
        QCOMPARE(result.total, 7);
        QCOMPARE(result.files.size(), 3);
        QVERIFY(result.truncated);
    }

    void onlyImagesAndDrivesAreScanned() {
        FakeTools tools;
        QVERIFY(!scanDeleted("relative.img", tools.options).error.isEmpty());
        QVERIFY(!scanDeleted(tools.dir.path().toUtf8(), tools.options).error.isEmpty()); // a folder
        QVERIFY(!scanDeleted("/nonexistent/disk", tools.options).error.isEmpty());
        QVERIFY(!scanDeleted("-r", tools.options).error.isEmpty());
        DeletedScanOptions missing = tools.options;
        missing.fls = "/nonexistent/fls";
        QVERIFY(scanDeleted(tools.image.toUtf8(), missing).error.contains("Sleuth Kit"));
    }

    void aFailingListingIsReported() {
        FakeTools tools;
        write(tools.dir.path() + "/fls", "#!/bin/sh\necho 'Cannot determine file system type' >&2\nexit 1\n", true);
        const DeletedScanResult result = tools.scan();
        QVERIFY(result.error.contains("Cannot determine file system type"));
        QVERIFY(result.error.contains("not a whole disk"));
        QVERIFY(result.files.isEmpty());
    }

    void scanningWritesNothing() {
        FakeTools tools;
        tools.listing(line("/a", "10", 5000));
        tools.data("10", QByteArray(5000, 'x'));
        auto contents = [&] {
            QFile in(tools.image);
            return in.open(QIODevice::ReadOnly) ? in.readAll() : QByteArray("(unreadable)");
        };
        const QByteArray before = contents();
        const qint64 modified = QFileInfo(tools.image).lastModified().toMSecsSinceEpoch();
        tools.scan();
        QCOMPARE(contents(), before);
        QCOMPARE(QFileInfo(tools.image).lastModified().toMSecsSinceEpoch(), modified);
    }

    void theCommandLineSaysTheSame() {
        FakeTools tools;
        QProcess find;
        find.start(APP_BINARY, {"find", "relative.img", "--json"});
        QVERIFY(find.waitForFinished());
        QCOMPARE(find.exitCode(), 1);
        QVERIFY(
            QJsonDocument::fromJson(find.readAllStandardOutput()).object()["error"].toString().contains("disk image"));
        find.start(APP_BINARY, {"find"});
        QVERIFY(find.waitForFinished());
        QCOMPARE(find.exitCode(), 1);
    }
};

QTEST_GUILESS_MAIN(DeletedTests)
#include "deleted_tests.moc"
