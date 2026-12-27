#include "verdict.h"

#include <cstring>

QString Texts::level(Level level) {
    switch (level) {
    case Level::Blocked: return tr("Blocked");
    case Level::Deleted: return tr("Deleted");
    case Level::Cleaned: return tr("Cleaned");
    case Level::Wiped: return tr("Wiped");
    }
    return {};
}

QString Texts::reason(Reason reason, int error) {
    switch (reason) {
    case Reason::None: return {};
    case Reason::OverwrittenInPlace: return tr("Overwritten in place on a hard disk, then deleted.");
    case Reason::SsdSpareArea: return tr("Overwritten, but an SSD's hidden spare area can't be reached.");
    case Reason::FlashSpareArea:
        return tr("Overwritten, but flash memory has a hidden spare area that can't be reached.");
    case Reason::DriveTypeUnknown:
        return tr(
            "Overwritten, but this drive doesn't say whether it is a hard disk, so old copies can't be ruled out.");
    case Reason::InMemory: return tr("Overwritten in memory, though swap may hold a copy.");
    case Reason::ShingledDrive:
        return tr("Overwritten, but this hard disk moves data around internally and may keep old copies.");
    case Reason::UsbHardDisk:
        return tr("Overwritten, but a hard disk behind a USB adapter may move data around internally, so old copies "
                  "can't be ruled out.");
    case Reason::LayeredVolume: return tr("Overwritten, but the volume manager may keep old copies in a snapshot.");
    case Reason::DriveInAFile:
        return tr("Overwritten, but this drive is a file on another drive, which may keep old copies.");
    case Reason::JournaledData: return tr("Overwritten, but this drive also writes contents to its journal.");
    case Reason::SmallFile:
        return tr("Overwritten, but some files are small enough to live in the filesystem's own records, which may "
                  "keep copies.");
    case Reason::ExtraData:
        return tr(
            "Overwritten, but it has extra data attached, such as where a download came from, which is only deleted.");
    case Reason::CopyOnWrite:
        return tr("This filesystem never overwrites in place, so the old contents stay until the space is reused.");
    case Reason::CopyOnWriteTrimmed:
        return tr("Can't be overwritten here, but the drive is told to discard the space. Snapshots may keep copies.");
    case Reason::Compressed:
        return tr(
            "Compressed files can't be overwritten in place, so the old contents stay until the space is reused.");
    case Reason::SharedContents:
        return tr("A snapshot or another file shares these contents, so they stay on the drive.");
    case Reason::NetworkDrive:
        return tr("On a network drive files can only be deleted. Nothing is promised about the contents.");
    case Reason::UnknownFilesystem:
        return tr("On this filesystem files can only be deleted. Nothing is promised about the contents.");
    case Reason::LinkOnly: return tr("Only the link is removed. What it points to isn't touched.");
    case Reason::NotFound: return tr("There is no such file.");
    case Reason::SystemFolder: return tr("This belongs to the system.");
    case Reason::HomeFolder: return tr("This is your home folder.");
    case Reason::HoldsHomeFolder: return tr("Your home folder is inside.");
    case Reason::MountedDrive: return tr("This is the top of a mounted drive.");
    case Reason::Subvolume: return tr("This is a btrfs subvolume or snapshot.");
    case Reason::SpecialFile: return tr("This is a device, socket or pipe, not a file.");
    case Reason::ReadOnlyDrive: return tr("The drive is read-only.");
    case Reason::NoPermission: return tr("You don't have permission to delete this.");
    case Reason::Locked: return tr("The file is locked against changes.");
    case Reason::Unreadable: return tr("This can't be read, so what is inside is unknown.");
    case Reason::TooDeep: return tr("The folders inside are nested too deeply.");
    case Reason::ReadOnlyKept: return tr("Read-only, so it was kept.");
    case Reason::ChangedSinceReview: return tr("It changed after you reviewed it, so it was kept.");
    case Reason::NewFilesInside: return tr("New files appeared inside, so the folder was kept.");
    case Reason::StillBeingWritten: return tr("Another program is still writing to it.");
    case Reason::VerifyFailed: return tr("The drive didn't return what was written, so the file was kept.");
    case Reason::SystemError: return tr("The system refused: %1").arg(QString::fromLocal8Bit(strerror(error)));
    }
    return {};
}

QString Texts::levelId(Level level) {
    switch (level) {
    case Level::Blocked: return "blocked";
    case Level::Deleted: return "deleted";
    case Level::Cleaned: return "cleaned";
    case Level::Wiped: return "wiped";
    }
    return {};
}

QString Texts::reasonId(Reason reason) {
    switch (reason) {
    case Reason::None: return "none";
    case Reason::OverwrittenInPlace: return "overwritten-in-place";
    case Reason::SsdSpareArea: return "ssd-spare-area";
    case Reason::FlashSpareArea: return "flash-spare-area";
    case Reason::DriveTypeUnknown: return "drive-type-unknown";
    case Reason::InMemory: return "in-memory";
    case Reason::ShingledDrive: return "shingled-drive";
    case Reason::UsbHardDisk: return "usb-hard-disk";
    case Reason::LayeredVolume: return "layered-volume";
    case Reason::DriveInAFile: return "drive-in-a-file";
    case Reason::JournaledData: return "journaled-data";
    case Reason::SmallFile: return "small-file";
    case Reason::ExtraData: return "extra-data";
    case Reason::CopyOnWrite: return "copy-on-write";
    case Reason::CopyOnWriteTrimmed: return "copy-on-write-trimmed";
    case Reason::Compressed: return "compressed";
    case Reason::SharedContents: return "shared-contents";
    case Reason::NetworkDrive: return "network-drive";
    case Reason::UnknownFilesystem: return "unknown-filesystem";
    case Reason::LinkOnly: return "link-only";
    case Reason::NotFound: return "not-found";
    case Reason::SystemFolder: return "system-folder";
    case Reason::HomeFolder: return "home-folder";
    case Reason::HoldsHomeFolder: return "holds-home-folder";
    case Reason::MountedDrive: return "mounted-drive";
    case Reason::Subvolume: return "subvolume";
    case Reason::SpecialFile: return "special-file";
    case Reason::ReadOnlyDrive: return "read-only-drive";
    case Reason::NoPermission: return "no-permission";
    case Reason::Locked: return "locked";
    case Reason::Unreadable: return "unreadable";
    case Reason::TooDeep: return "too-deep";
    case Reason::ReadOnlyKept: return "read-only-kept";
    case Reason::ChangedSinceReview: return "changed-since-review";
    case Reason::NewFilesInside: return "new-files-inside";
    case Reason::StillBeingWritten: return "still-being-written";
    case Reason::VerifyFailed: return "verify-failed";
    case Reason::SystemError: return "system-error";
    }
    return {};
}
