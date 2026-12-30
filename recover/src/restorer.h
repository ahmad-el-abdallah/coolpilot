#pragma once

#include "entry.h"

#include <QJsonArray>
#include <QMutex>
#include <QString>
#include <QVector>

#include <atomic>

// Copies found files to a new folder. Runs on a thread of its own; everything it reads comes from `fd`, which is
// open for reading only.
class Restorer {
public:
    struct Report {
        int verified = 0; // a checksum inside the file proves it is whole
        int restored = 0; // written completely, and nothing looks wrong
        int damaged = 0;  // written, but part of it is missing or wrong
        int failed = 0;
        qint64 bytes = 0;
        bool stopped = false;
        QString error;       // why it ended early
        QJsonArray problems; // the first ones: {name, why}
    };

    Restorer(int fd, QString drive, QString folder)
        : m_fd(fd), m_drive(std::move(drive)), m_folder(std::move(folder)) {}

    Report run(const QVector<Entry> &entries); // makes `folder`, which must not exist yet
    void stop() { m_stop = true; }
    qint64 bytesDone() const { return m_bytes; }
    int filesDone() const { return m_files; }

    // A name from an old drive made safe for a file here: no folders, no control characters, not too long.
    static QString safeName(const QString &name);

private:
    enum class Outcome { Whole, Gaps, Failed };
    Outcome write(const Entry &entry, const QString &path, QString *why);
    QString folderFor(const QString &folder);

    int m_fd;
    QString m_drive; // the read-only file The Sleuth Kit reads compressed files from
    QString m_folder;
    std::atomic_bool m_stop{false};
    std::atomic<qint64> m_bytes{0};
    std::atomic_int m_files{0};
};
