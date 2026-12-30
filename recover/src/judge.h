#pragma once

#include "entry.h"

#include <functional>

// Reads up to `length` bytes at `offset` of the drive.
using ReadAt = std::function<QByteArray(qint64 offset, qint64 length)>;

// `length` bytes of the file from `at`, put together from its pieces. Shorter when the drive can't be read there.
QByteArray readFile(const Entry &entry, qint64 at, qint64 length, const ReadAt &read);
// Looks at the beginning, and further when that is empty. `overwritten`: another file uses some of its space.
Entry::State judge(const Entry &entry, bool overwritten, const ReadAt &read, QByteArray *head = nullptr);
