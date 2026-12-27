#pragma once

#include <QByteArray>
#include <QByteArrayList>
#include <QVector>

#include <atomic>
#include <functional>
#include <sys/types.h>

#include "throttle.h"
#include "wiper.h"

// How much stays free on the drive the desktop runs from, so a full drive
// can't break it.
constexpr qint64 SYSTEM_RESERVE = 5LL << 30;
// What the temporary folder is called, so a leftover one can be found again.
inline constexpr char leftoverPrefix[] = ".coolpilot-wipe-free-";

struct FreeSpaceOptions {
    // A folder on the drive, which the user can write in.
    QByteArray folder;
    // Stop while this much is still free.
    qint64 reserve = 0;
    qint64 fileSize = 1LL << 30;
    // Asked now and then: is the filesystem running out of room for its own
    // records, which would leave nothing for anything else?
    std::function<bool()> metadataLow;
    // A stand-in for the system call, so tests can make a drive fail.
    std::function<ssize_t(int, const void *, size_t, off_t)> write;
};

struct FreeSpaceResult {
    // Full is the one that proves the free space was reached.
    enum class End { Full, Reserve, MetadataLow, Stopped, Failed };

    End end = End::Failed;
    qint64 written = 0;
    // What a normal user can still write afterwards.
    qint64 freeAfter = 0;
    // Free, but kept back for administrators, so it can't be overwritten.
    qint64 keptBySystem = 0;
    // What still showed as free when no more could be written: space the
    // filesystem keeps for its own use, which a write can't reach.
    qint64 unwritable = 0;
    int error = 0;
    // False when the temporary files are still there, and the drive still full.
    bool cleaned = false;
    QByteArray leftover;
};

// Fills a drive's free space with random data in a hidden temporary folder,
// then deletes it all again. Knows nothing about windows.
class FreeSpaceWiper {
public:
    explicit FreeSpaceWiper(FreeSpaceOptions options);

    FreeSpaceResult run();
    // From any thread: stop at the next safe place. Cleaning up still happens.
    void stop() { m_stop = true; }
    // Called now and then from the working thread.
    std::function<void(const WipeProgress &)> onProgress;

private:
    void report(bool always = false);

    FreeSpaceOptions m_options;
    std::atomic_bool m_stop{false};
    WipeProgress m_progress;
    Throttle m_throttle;
};

struct Leftover {
    QByteArray path;
    qint64 bytes = 0;
    int files = 0;
};

// Temporary folders an interrupted wipe left, found directly in these folders.
QVector<Leftover> findLeftovers(const QByteArrayList &folders);
// Removes one of them. Refuses anything that isn't such a folder.
bool removeLeftover(const QByteArray &path, int *error = nullptr);
