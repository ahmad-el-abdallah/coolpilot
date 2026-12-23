#pragma once

#include <QCoreApplication>
#include <QString>

// How much a wipe can promise, weakest first, so the promise for a folder is
// the smallest of its files'.
enum class Level { Blocked, Deleted, Cleaned, Wiped };

// Why a promise is no stronger than it is, why something is refused, or what
// went wrong. The engine speaks in these; Texts turns them into words, so a
// language switch reaches every line and the JSON stays the same everywhere.
enum class Reason {
    None,
    // Promises.
    OverwrittenInPlace,
    SsdSpareArea,
    FlashSpareArea,
    DriveTypeUnknown,
    InMemory,
    ShingledDrive,
    UsbHardDisk,
    LayeredVolume,
    DriveInAFile,
    JournaledData,
    SmallFile,
    ExtraData,
    CopyOnWrite,
    CopyOnWriteTrimmed,
    Compressed,
    SharedContents,
    NetworkDrive,
    UnknownFilesystem,
    LinkOnly,
    // Refusals.
    NotFound,
    SystemFolder,
    HomeFolder,
    HoldsHomeFolder,
    MountedDrive,
    Subvolume,
    SpecialFile,
    ReadOnlyDrive,
    NoPermission,
    Locked,
    Unreadable,
    TooDeep,
    // What a wipe can run into.
    ReadOnlyKept,
    ChangedSinceReview,
    NewFilesInside,
    StillBeingWritten,
    VerifyFailed,
    SystemError,
};

struct Verdict {
    Level level = Level::Blocked;
    Reason reason = Reason::None;
    // Whether the contents are overwritten where they are before deleting.
    bool overwrite = false;
};

class Texts {
    Q_DECLARE_TR_FUNCTIONS(Texts)

public:
    static QString level(Level level);
    static QString reason(Reason reason, int error = 0);
    // Names that never change with the language, for --json.
    static QString levelId(Level level);
    static QString reasonId(Reason reason);
};
