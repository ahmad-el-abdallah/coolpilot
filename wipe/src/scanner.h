#pragma once

#include <QByteArray>
#include <QHash>
#include <QString>
#include <QStringList>

#include <atomic>
#include <vector>

#include "driveinfo.h"

struct statx;

// One file, folder or link as it was when the user reviewed it. The wipe
// compares against this, so nothing that arrived later is ever touched.
struct Node {
    enum class Type { File, Folder, Link, Special };

    QByteArray name;
    Type type = Type::File;
    quint32 deviceMajor = 0, deviceMinor = 0;
    quint64 inode = 0;
    quint64 mountId = 0;
    qint64 birth = 0; // ns, 0 when the filesystem doesn't say
    qint64 modified = 0;
    qint64 size = 0;
    quint32 names = 1; // hard links
    bool hidden = false;
    // The owner took away their own write permission, or Windows' read-only
    // flag is set. Clearing it is the user's choice.
    bool readOnly = false;
    // Set when the wipe must leave this alone.
    Reason skip = Reason::None;
    Verdict verdict;
    // Bytes the wipe will write, for the progress bar.
    qint64 work = 0;
    std::vector<Node> children;

    // Whether info still describes this. FAT can't be asked for an inode, so
    // there the size and time have to match instead.
    bool matches(const struct statx &info, bool stableInodes) const;
};

struct ScanItem {
    QByteArray path;
    Node root;
    DriveInfo drive;
    Verdict verdict;

    qint64 bytes = 0;
    qint64 work = 0;
    qint64 files = 0; // files and links that will go
    qint64 folders = 0;
    qint64 hidden = 0;
    qint64 links = 0;
    qint64 readOnly = 0;
    qint64 skipped = 0;
    // Hard links elsewhere that lose their contents too.
    qint64 namesElsewhere = 0;
    QStringList openIn; // programs with something in here open

    // The first few of each, to show; the counts above are complete.
    QVector<QByteArray> hiddenPaths;
    QVector<QPair<QByteArray, Reason>> skippedPaths;

    bool blocked() const { return verdict.level == Level::Blocked; }
    static constexpr int shown = 200;
};

// One scanner serves one review, on one thread: it looks at the drives and at
// what other programs have open once, however many files are in the list.
class Scanner {
public:
    explicit Scanner(const QByteArray &home = {}, DriveSource drives = {});

    // Looks at a path and everything inside it. Changes nothing.
    ScanItem scan(const QByteArray &path, const std::atomic_bool *cancel = nullptr) const;

    // The path with its folder resolved but its last part kept, so a link
    // stays the link. Empty when the folder doesn't exist.
    static QByteArray itemPath(const QByteArray &path);
    static bool isInside(const QByteArray &path, const QByteArray &folder);
    Reason blockedPath(const QByteArray &itemPath) const;

private:
    struct Walk;
    void visit(Walk &walk, int folder, Node &node, const QByteArray &path, bool folderWritable, int depth) const;

    QByteArray m_home;
    DriveSource m_drives;
    mutable bool m_openRead = false;
    mutable QHash<QByteArray, QString> m_open; // path to program
};
