#pragma once

#include <QByteArray>
#include <QSet>
#include <QString>

// The physical disks ("sda", "nvme0n1") that a file or folder is stored on, through encryption, LVM and btrfs.
// Empty when it isn't on a disk of this computer (memory, a network drive).
QSet<QString> disksOf(const QByteArray &path);
// The same for a block device by name ("dm-0", "sdb1").
QSet<QString> disksUnder(const QString &blockName);
