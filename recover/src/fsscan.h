#pragma once

#include <QByteArray>

// The two jobs that read an old drive's own records with The Sleuth Kit's library. They run as separate processes
// (`coolpilot-recover scan` and `cat`): damaged records can crash a parser, and then only that process ends.

// Prints one JSON line for each volume and each deleted file with contents, then {"done": true}.
int runScan(const QByteArray &image);
// Writes the contents of one file to stdout: for files NTFS compressed, which can't be read as plain pieces.
int runCat(const QByteArray &image, qint64 volume, quint64 id);
