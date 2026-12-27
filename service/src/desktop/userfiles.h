#pragma once
// Files in a desktop user's home. The service is root, so everything here runs with the user's own file rights
// (setfsuid and setfsgid, and none of root's extra groups, for the length of one call): a link in the home that points
// at a file the user can't touch (/etc/shadow) is refused by the kernel, a link to the user's own files (dotfiles kept
// in a git folder) works, and what is created belongs to the user without a chown. The service is single-threaded,
// which is what makes changing the thread's rights safe.
#include "base/failure.h"

#include <QString>

#include <optional>

namespace userFiles {

// Why a file could not be read or written: `message` is "[Errno 13] Permission denied: '/path'", `reason` only
// "Permission denied"
struct FileFailure : Failure {
    QString reason;
    int err = 0;
};

// The text of a file, None if it can't be read. uid 0: a system file, read as root.
std::optional<QString> read(const QString &path, uint uid);
// Writes it (folders made as needed). Throws FileFailure.
void write(const QString &path, const QString &text, uint uid);
// Deletes a file; one that is not there is fine. Throws FileFailure.
void remove(const QString &path, uint uid);
// Copies `path` next to itself with the time in the name; the path of the copy. Throws FileFailure.
QString backUp(const QString &path, uint uid);

} // namespace userFiles
