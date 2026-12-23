#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QTemporaryDir>
#include <QtTest>

#include <sys/stat.h>
#include <unistd.h>

#include "trash.h"

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return QDir().mkpath(QFileInfo(path).path()) && file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

QByteArray bytes(const QString &path) { return QFile::encodeName(path); }

// A freedesktop trash entry: the item and its .trashinfo.
void trashed(const QString &trash, const QString &name, const QByteArray &contents, const QString &origin) {
    QVERIFY(write(trash + "/files/" + name, contents));
    QVERIFY(write(trash + "/info/" + name + ".trashinfo",
                  QByteArray("[Trash Info]\nPath=") + QUrl::toPercentEncoding(origin, "/") + "\nDeletionDate=2026-12-01T10:00:00\n"));
}

QStringList names(const TrashListing &listing) {
    QStringList out;
    for (const TrashItem &item : listing.items)
        out << item.name;
    out.sort();
    return out;
}

// $I file, version 2: version, size, FILETIME, length, UTF-16 path.
QByteArray recycleRecord(const QString &path) {
    QByteArray out;
    auto put = [&](quint64 value, int count) {
        for (int i = 0; i < count; ++i)
            out.append(char((value >> (8 * i)) & 0xff));
    };
    put(2, 8);
    put(5, 8);
    put((1780000000ULL + 11644473600ULL) * 10000000ULL, 8);
    put(quint64(path.size() + 1), 4);
    for (const QChar c : path)
        put(c.unicode(), 2);
    put(0, 2);
    return out;
}

// The helper, started the way CoolPilot starts it, but with a home of its own.
class Helper {
public:
    // `tops` are the only drives it looks in besides the home trash: never the real ones.
    Helper(const QString &home, const QString &share, const QString &tops = {}) {
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert("HOME", home);
        env.insert("XDG_DATA_HOME", share);
        env.insert("COOLPILOT_WIPE_TRASH_TOPS", tops);
        process.setProcessEnvironment(env);
        process.start(APP_BINARY, {"worker"});
        started = process.waitForStarted();
        wait([](const QJsonObject &e) { return e["event"] == "hello"; });
    }
    ~Helper() {
        process.closeWriteChannel();
        process.waitForFinished(10000);
    }
    void send(const QJsonObject &command) { process.write(QJsonDocument(command).toJson(QJsonDocument::Compact) + "\n"); }
    // Reads events until one satisfies the test.
    template <class F> QJsonObject wait(F test, int seconds = 20) {
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed() < seconds * 1000) {
            while (!process.canReadLine() && timer.elapsed() < seconds * 1000)
                process.waitForReadyRead(200);
            if (!process.canReadLine())
                break;
            const QJsonObject event = QJsonDocument::fromJson(process.readLine()).object();
            if (test(event))
                return event;
        }
        return {};
    }
    QJsonObject ask(const QString &cmd, const QString &reply) {
        send({{"cmd", cmd}, {"req", 1}});
        return wait([&](const QJsonObject &e) { return e["event"] == reply; });
    }
    // Adds paths and waits until every one has been looked at.
    bool add(const QStringList &paths) {
        QJsonArray list;
        for (const QString &path : paths)
            list << path;
        send({{"cmd", "add"}, {"paths", list}});
        int scanned = 0;
        wait([&](const QJsonObject &e) {
            if (e["event"] == "scanned" || e["event"] == "notice")
                ++scanned;
            return scanned == paths.size();
        });
        return scanned == paths.size();
    }
    QJsonObject wipe() {
        send({{"cmd", "wipe"}});
        return wait([](const QJsonObject &e) { return e["event"] == "wiped"; });
    }
    QProcess process;
    bool started = false;
};

} // namespace

class TrashTests : public QObject {
    Q_OBJECT

    uid_t me = getuid();

private slots:
    void homeTrashIsListed() {
        QTemporaryDir dir;
        trashed(dir.path() + "/Trash", "a.txt", "aaaa", "/home/x/Documents/a dir/a.txt");
        QVERIFY(write(dir.path() + "/Trash/files/orphan", "no record"));
        QVERIFY(QDir().mkpath(dir.path() + "/Trash/files/folder"));
        const TrashListing found = findTrash(bytes(dir.path() + "/Trash"), {}, me);
        QCOMPARE(names(found), QStringList({"a.txt", "folder", "orphan"}));
        for (const TrashItem &item : found.items) {
            QCOMPARE(item.where, QString("home"));
            if (item.name == "a.txt") {
                QCOMPARE(item.origin, QString("/home/x/Documents/a dir/a.txt"));
                QCOMPARE(item.deleted, QString("2026-12-01T10:00:00"));
                QCOMPARE(item.bytes, 4);
                QCOMPARE(item.type, QString("file"));
                QVERIFY(item.infoPath.endsWith("/info/a.txt.trashinfo"));
            }
            if (item.name == "orphan")
                QVERIFY(item.origin.isEmpty());
            if (item.name == "folder")
                QCOMPARE(item.type, QString("folder"));
        }
        QVERIFY(!findTrash(bytes(dir.path() + "/missing"), {}, me).items.size());
    }

    void aLinkedTrashIsRefused() {
        QTemporaryDir dir;
        trashed(dir.path() + "/real", "a", "a", "/x/a");
        QVERIFY(QFile::link(dir.path() + "/real", dir.path() + "/Trash"));
        QVERIFY(findTrash(bytes(dir.path() + "/Trash"), {}, me).items.isEmpty());
    }

    void driveTrashIsOnlyTheUsersOwn() {
        QTemporaryDir dir;
        const QString top = dir.path();
        trashed(top + "/.Trash-" + QString::number(me), "mine", "m", "x/mine");
        trashed(top + "/.Trash-" + QString::number(me + 1), "theirs", "t", "x/theirs");
        // Relative paths are relative to the top of the drive.
        const TrashListing found = findTrash({}, {bytes(top)}, me);
        QCOMPARE(names(found), QStringList({"mine"}));
        QCOMPARE(found.items[0].origin, top + "/x/mine");
        QCOMPARE(found.items[0].where, top);
        // The same folder looked at as somebody else's: it isn't theirs to list.
        QVERIFY(findTrash({}, {bytes(top)}, me + 1).items.isEmpty());
    }

    void aSymlinkedDriveTrashIsRefused() {
        QTemporaryDir dir;
        trashed(dir.path() + "/elsewhere", "a", "a", "x/a");
        QVERIFY(QFile::link(dir.path() + "/elsewhere", dir.path() + "/.Trash-" + QString::number(me)));
        QVERIFY(findTrash({}, {bytes(dir.path())}, me).items.isEmpty());
    }

    void sharedTrashNeedsTheStickyBit() {
        QTemporaryDir dir;
        const QString shared = dir.path() + "/.Trash";
        trashed(shared + "/" + QString::number(me), "mine", "m", "x/mine");
        trashed(shared + "/" + QString::number(me + 1), "theirs", "t", "x/theirs");
        // Not sticky: not the shared trash the spec describes.
        QVERIFY(findTrash({}, {bytes(dir.path())}, me).items.isEmpty());
        QCOMPARE(chmod(qPrintable(shared), 01777), 0);
        QCOMPARE(names(findTrash({}, {bytes(dir.path())}, me)), QStringList({"mine"}));
    }

    void recycleBinPairsContentsWithRecord() {
        QTemporaryDir dir;
        const QString sid = dir.path() + "/$RECYCLE.BIN/S-1-5-21-1-2-3-1001";
        QVERIFY(write(sid + "/$RABC123.txt", "contents"));
        QVERIFY(write(sid + "/$IABC123.txt", recycleRecord("C:\\Users\\Me\\taxes.txt")));
        QVERIFY(write(sid + "/desktop.ini", "x"));
        QVERIFY(write(sid + "/$IORPHAN.txt", recycleRecord("C:\\x")));
        // Not an account folder.
        QVERIFY(write(dir.path() + "/$RECYCLE.BIN/other/$Rzzz", "z"));
        const TrashListing found = findTrash({}, {bytes(dir.path())}, me);
        QCOMPARE(names(found), QStringList({"$RABC123.txt"}));
        QCOMPARE(found.items[0].origin, QString("C:/Users/Me/taxes.txt"));
        QCOMPARE(found.items[0].kind, QString("windows"));
        QVERIFY(found.items[0].deleted.startsWith("2026-"));
        QVERIFY(found.items[0].infoPath.endsWith("/$IABC123.txt"));
    }

    void theLimitTruncates() {
        QTemporaryDir dir;
        for (int i = 0; i < 5; ++i)
            trashed(dir.path() + "/Trash", QString("f%1").arg(i), "x", "/x");
        const TrashListing found = findTrash(bytes(dir.path() + "/Trash"), {}, me, 3);
        QCOMPARE(found.items.size(), 3);
        QVERIFY(found.truncated);
    }

    void recordsBelongToDirectChildren() {
        const QByteArray home = "/h/Trash";
        QCOMPARE(trashInfoFor("/h/Trash/files/a b", home, me), QByteArray("/h/Trash/info/a b.trashinfo"));
        const QByteArray mine = "/mnt/d/.Trash-" + QByteArray::number(qulonglong(me));
        QCOMPARE(trashInfoFor(mine + "/files/x", home, me), mine + "/info/x.trashinfo");
        QCOMPARE(trashInfoFor("/mnt/d/.Trash-" + QByteArray::number(qulonglong(me + 1)) + "/files/x", home, me), QByteArray());
        QCOMPARE(trashInfoFor("/mnt/d/.Trash/" + QByteArray::number(qulonglong(me)) + "/files/x", home, me),
                 "/mnt/d/.Trash/" + QByteArray::number(qulonglong(me)) + "/info/x.trashinfo");
        QCOMPARE(trashInfoFor("/mnt/d/$RECYCLE.BIN/S-1-5/$Rabc.txt", home, me), QByteArray("/mnt/d/$RECYCLE.BIN/S-1-5/$Iabc.txt"));
        QCOMPARE(trashInfoFor("/mnt/d/$RECYCLE.BIN/S-1-5/desktop.ini", home, me), QByteArray());
        // Deeper than the direct children, or a plain folder: no record.
        QCOMPARE(trashInfoFor("/h/Trash/files/dir/inner", home, me), QByteArray());
        QCOMPARE(trashInfoFor("/h/Documents/x", home, me), QByteArray());
    }

    void trashFoldersAreNotItems() {
        const QByteArray home = "/h/Trash";
        const QByteArray mine = QByteArray::number(qulonglong(me));
        for (const QByteArray &path : {QByteArray("/h/Trash"), QByteArray("/h/Trash/files"), QByteArray("/h/Trash/info"),
                                       "/mnt/d/.Trash-" + mine, "/mnt/d/.Trash-" + mine + "/files", QByteArray("/mnt/d/.Trash"),
                                       "/mnt/d/.Trash/" + mine, QByteArray("/mnt/d/$RECYCLE.BIN"),
                                       QByteArray("/mnt/d/$RECYCLE.BIN/S-1-5-21")})
            QVERIFY2(isTrashFolder(path, home, me), path.constData());
        for (const QByteArray &path : {QByteArray("/h/Trash/files/x"), QByteArray("/h/files"), QByteArray("/h/Trashy"),
                                       "/mnt/d/.Trash-" + QByteArray::number(qulonglong(me + 1))})
            QVERIFY2(!isTrashFolder(path, home, me), path.constData());
    }

    // The helper itself, with a home folder of its own

    void theHelperListsTrashWiresRecordToItem() {
        QTemporaryDir dir;
        const QString home = dir.path() + "/home", share = home + "/.local/share", trash = share + "/Trash";
        trashed(trash, "secret.txt", QByteArray(3000, 's'), "/home/x/secret.txt");
        trashed(trash, "other.txt", "other", "/home/x/other.txt");
        Helper helper(home, share);
        QVERIFY(helper.started);

        const QJsonObject listing = helper.ask("trash", "trash");
        QCOMPARE(listing["items"].toArray().size(), 2);
        // The records' own paths are not offered to the page.
        QVERIFY(!listing["items"].toArray()[0].toObject().contains("infoPath"));

        QVERIFY(helper.add({trash + "/files/secret.txt"}));
        const QJsonObject done = helper.wipe();
        const QJsonObject result = done["results"].toArray()[0].toObject();
        QVERIFY(result["complete"].toBool());
        QCOMPARE(result["record"].toString(), QString("removed"));
        QVERIFY(!QFileInfo::exists(trash + "/files/secret.txt"));
        QVERIFY(!QFileInfo::exists(trash + "/info/secret.txt.trashinfo"));
        // The neighbour is untouched, record and all.
        QVERIFY(QFileInfo::exists(trash + "/files/other.txt"));
        QVERIFY(QFileInfo::exists(trash + "/info/other.txt.trashinfo"));
    }

    void theHelperLooksOnlyOnTheDrivesItIsGiven() {
        QTemporaryDir dir;
        const QString home = dir.path() + "/home", share = home + "/.local/share", drive = dir.path() + "/drive";
        trashed(share + "/Trash", "a.txt", "aaa", "/x/a.txt");
        trashed(drive + "/.Trash-" + QString::number(me), "b.txt", "bbb", "docs/b.txt");
        trashed(drive + "/.Trash-" + QString::number(me + 1), "c.txt", "ccc", "docs/c.txt");
        {
            Helper helper(home, share);
            QCOMPARE(helper.ask("trash", "trash")["items"].toArray().size(), 1);
        }
        Helper helper(home, share, drive);
        const QJsonArray items = helper.ask("trash", "trash")["items"].toArray();
        QCOMPARE(items.size(), 2);
        // A trashed item on a drive is wiped with its record, like one at home.
        QVERIFY(helper.add({drive + "/.Trash-" + QString::number(me) + "/files/b.txt"}));
        const QJsonObject result = helper.wipe()["results"].toArray()[0].toObject();
        QCOMPARE(result["record"].toString(), QString("removed"));
        QVERIFY(!QFileInfo::exists(drive + "/.Trash-" + QString::number(me) + "/info/b.txt.trashinfo"));
        QVERIFY(QFileInfo::exists(drive + "/.Trash-" + QString::number(me + 1) + "/info/c.txt.trashinfo"));
    }

    void aChangedRecordIsLeftAlone() {
        QTemporaryDir dir;
        const QString home = dir.path() + "/home", share = home + "/.local/share", trash = share + "/Trash";
        trashed(trash, "a.txt", "aaa", "/x/a.txt");
        Helper helper(home, share);
        QVERIFY(helper.add({trash + "/files/a.txt"}));
        // Replaced after the review: a different file now.
        QVERIFY(QFile::remove(trash + "/info/a.txt.trashinfo"));
        QVERIFY(write(trash + "/info/a.txt.trashinfo", "[Trash Info]\nPath=/new\n"));
        const QJsonObject result = helper.wipe()["results"].toArray()[0].toObject();
        QVERIFY(result["complete"].toBool());
        QCOMPARE(result["record"].toString(), QString("failed"));
        QVERIFY(QFileInfo::exists(trash + "/info/a.txt.trashinfo"));
    }

    void aKeptItemKeepsItsRecord() {
        QTemporaryDir dir;
        const QString home = dir.path() + "/home", share = home + "/.local/share", trash = share + "/Trash";
        trashed(trash, "a.txt", "aaa", "/x/a.txt");
        Helper helper(home, share);
        QVERIFY(helper.add({trash + "/files/a.txt"}));
        QVERIFY(QFile::remove(trash + "/files/a.txt"));
        QVERIFY(write(trash + "/files/a.txt", "a different file"));
        const QJsonObject result = helper.wipe()["results"].toArray()[0].toObject();
        QVERIFY(!result["complete"].toBool());
        QCOMPARE(result["record"].toString(), QString("kept"));
        QVERIFY(QFileInfo::exists(trash + "/info/a.txt.trashinfo"));
        QCOMPARE(QFile(trash + "/files/a.txt").size(), 16);
    }

    void withoutARecordNothingIsLeft() {
        QTemporaryDir dir;
        const QString home = dir.path() + "/home", share = home + "/.local/share", trash = share + "/Trash";
        QVERIFY(write(trash + "/files/lonely", "x"));
        Helper helper(home, share);
        QVERIFY(helper.add({trash + "/files/lonely"}));
        QCOMPARE(helper.wipe()["results"].toArray()[0].toObject()["record"].toString(), QString("none"));
    }

    void aWholeTrashFolderIsNotAdded() {
        QTemporaryDir dir;
        const QString home = dir.path() + "/home", share = home + "/.local/share", trash = share + "/Trash";
        trashed(trash, "a.txt", "aaa", "/x/a.txt");
        Helper helper(home, share);
        helper.send({{"cmd", "add"}, {"paths", QJsonArray{trash + "/files", trash}}});
        int notices = 0;
        helper.wait([&](const QJsonObject &e) {
            if (e["event"] == "notice" && e["kind"] == "trash-folder")
                ++notices;
            return notices == 2;
        });
        QCOMPARE(notices, 2);
        QVERIFY(QFileInfo::exists(trash + "/files/a.txt"));
        QVERIFY(QFileInfo::exists(trash + "/info/a.txt.trashinfo"));
    }
};

QTEST_GUILESS_MAIN(TrashTests)
#include "trash_tests.moc"
