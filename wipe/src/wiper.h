#pragma once

#include <QByteArray>
#include <QVector>

#include <atomic>
#include <functional>
#include <sys/types.h>

#include "scanner.h"
#include "throttle.h"

struct WipeOptions {
    // The user's answer to "also delete read-only items?".
    bool clearReadOnly = false;
    DriveSource drives;
    // Stand-ins for the system calls, so tests can make a drive fail.
    std::function<ssize_t(int, const void *, size_t, off_t)> write;
    std::function<ssize_t(int, void *, size_t, off_t)> read;
};

struct Problem {
    enum class State {
        Untouched,         // nothing was changed
        PartlyOverwritten, // some of the contents are gone; the file is still there
        Emptied,           // the contents are gone; the name is still there
    };
    QByteArray path;
    State state = State::Untouched;
    Reason reason = Reason::None;
    int error = 0; // errno, with Reason::SystemError
};

struct ItemResult {
    QByteArray path;
    // The promise that was kept for everything that was removed.
    Level level = Level::Blocked;
    qint64 removed = 0;     // files and links
    qint64 expected = 0;    // files and links that were to go
    bool complete = false;  // the item itself is gone
    bool stopped = false;   // the user stopped before it was finished
    // The first of what was left behind and why; problemCount is complete.
    QVector<Problem> problems;
    qint64 problemCount = 0;

    qint64 count(Problem::State state) const;
};

struct WipeProgress {
    int item = 0;
    QByteArray path;
    qint64 bytesDone = 0; // written and read back
    qint64 bytesTotal = 0;
    qint64 filesDone = 0;
    qint64 filesTotal = 0;
};

// Wipes what a Scanner reviewed, one item after another, on the calling
// thread. Knows nothing about windows.
class Wiper {
public:
    explicit Wiper(WipeOptions options = {});

    QVector<ItemResult> run(const QVector<ScanItem> &items);
    // From any thread: stop at the next safe place.
    void stop() { m_stop = true; }
    // Called now and then from the working thread.
    std::function<void(const WipeProgress &)> onProgress;

private:
    struct Job;

    bool wipeNode(Job &job, int folder, const Node &node, const QByteArray &path);
    bool wipeFile(Job &job, int folder, const Node &node, const QByteArray &path);
    bool wipeFolder(Job &job, int folder, const Node &node, const QByteArray &path);
    bool overwrite(Job &job, int fd, const Node &node, const QByteArray &path, bool *touched);
    bool remove(Job &job, int folder, const Node &node, const QByteArray &path, class Fd &held, Problem::State state);
    bool unlock(Job &job, int folder, const Node &node, const QByteArray &path);
    void report(bool always = false);

    WipeOptions m_options;
    std::atomic_bool m_stop{false};
    WipeProgress m_progress;
    Throttle m_throttle;
};
