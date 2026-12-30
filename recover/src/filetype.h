#pragma once

#include <QByteArray>
#include <QString>

// What a file is, from its name and from how its contents begin, and whether contents are whole.
namespace filetype {

constexpr int HEAD = 4096; // bytes from the start that sniff() and fits() look at

// The usual extension for contents that begin like this ("jpg", "zip"), or "" when they aren't known.
QString sniff(const QByteArray &head);

enum class Fit { Yes, No, Unknown };
// Do contents that begin like this belong to a file with this extension? Unknown when the format has no fixed
// beginning.
Fit fits(const QString &extension, const QByteArray &head);

// "photo", "video", "music", "document", "archive" or "other"
QString kindOf(const QString &extension);
QString extensionOf(const QString &name);

enum class Check { Good, Bad, CantTell };
// Reads the whole file. Good only when a checksum inside the format proves every part (PNG, ZIP and what is built on
// it, gzip). JPEG has none: a broken one can be told, a whole one can't be proved.
Check check(const QString &path);

} // namespace filetype
