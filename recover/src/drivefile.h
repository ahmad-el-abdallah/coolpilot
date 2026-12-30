#pragma once

#include <QString>

#include <atomic>
#include <thread>

struct fuse;

// Shows an open drive (or a copy of one) as read-only files, so that ordinary programs can read what only this
// program was given access to: a file descriptor can't be opened again by another program.
//   drive.img                the whole of it
//   part-<from>-<size>.img   a piece of it, for any piece
// The files are the user's alone, and there is no way to write to them.
class DriveFile {
public:
    // `fd` stays the caller's. `folder` is where the files appear; it is made, and removed again.
    DriveFile(int fd, const QString &folder);
    ~DriveFile();
    DriveFile(const DriveFile &) = delete;
    DriveFile &operator=(const DriveFile &) = delete;

    bool start(QString *error);
    QString whole() const { return m_folder + "/drive.img"; }
    QString part(qint64 from, qint64 size) const {
        return QString("%1/part-%2-%3.img").arg(m_folder).arg(from).arg(size);
    }

    qint64 size() const { return m_size; }
    // How far programs have read, from the start of the drive, since resetFurthest()
    qint64 furthest() const { return m_furthest; }
    void resetFurthest() { m_furthest = 0; }
    qint64 badReads() const { return m_badReads; } // places the drive could not read
    bool gone() const { return m_gone; }           // the drive was unplugged

    // Used by the file system's own calls
    int read(char *buffer, size_t length, qint64 at);
    bool find(const char *name, qint64 *from, qint64 *size) const;

    // Removes what a helper that was killed left behind in this folder of folders.
    static void cleanUp(const QString &parent);

private:
    int m_fd;
    qint64 m_size = 0;
    QString m_folder;
    fuse *m_fuse = nullptr;
    std::thread m_thread;
    std::atomic<qint64> m_furthest{0}, m_badReads{0};
    std::atomic_bool m_gone{false};
};
