#pragma once

#include <QByteArray>
#include <QVector>

#include <sys/stat.h>

#include "driveinfo.h"

// Small wrappers around what Linux tells about one open file.

struct Range {
    qint64 start = 0;
    qint64 end = 0;
};

struct Layout {
    FileTraits traits;
    // Where the file has space on the drive. A sparse file's holes have none,
    // and writing to them would only fill the drive.
    QVector<Range> ranges;
};

// With flush, contents that haven't reached the drive yet are written first,
// so the layout is the final one. Fails with errno set.
bool readLayout(int fd, qint64 size, bool flush, Layout *layout);

struct DosFlags {
    bool ntfs = false;
    bool readOnly = false;
    bool hidden = false;
    bool compressed = false;
};
// The flags Windows keeps on NTFS, FAT and exFAT files; all false elsewhere.
DosFlags readDosFlags(int fd);
bool clearDosReadOnly(int fd);

// statx on a name without following it, or on an open file when name is null.
bool statOf(int folder, const char *name, struct statx *info);
qint64 nanoseconds(const statx_timestamp &time);

// The path that reaches an open file again, for calls that refuse O_PATH.
QByteArray procPath(int fd);

class Fd {
public:
    explicit Fd(int fd = -1) : m_fd(fd) {}
    ~Fd() { reset(); }
    Fd(const Fd &) = delete;
    Fd &operator=(const Fd &) = delete;
    void reset(int fd = -1);
    int get() const { return m_fd; }
    bool valid() const { return m_fd >= 0; }

private:
    int m_fd;
};
