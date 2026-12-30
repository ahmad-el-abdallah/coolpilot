#include "judge.h"

#include "filetype.h"
#include "wipetag.h"

#include <algorithm>

QByteArray readFile(const Entry &entry, qint64 at, qint64 length, const ReadAt &read) {
    length = std::min(length, entry.size - at);
    if (length <= 0) return {};
    if (!entry.inlined.isEmpty()) return entry.inlined.mid(at, length);
    QByteArray out;
    qint64 begin = 0; // where the run begins in the file
    for (const Run &r : entry.runs) {
        const qint64 inside = at + out.size() - begin;
        if (inside < r.length) {
            const qint64 want = std::min(r.length - inside, length - out.size());
            const QByteArray part = r.from < 0 ? QByteArray(want, '\0') : read(r.from + inside, want);
            out += part;
            if (part.size() < want || out.size() >= length) break;
        }
        begin += r.length;
    }
    return out;
}

Entry::State judge(const Entry &entry, bool overwritten, const ReadAt &read, QByteArray *head) {
    using State = Entry::State;
    const QByteArray start = readFile(entry, 0, filetype::HEAD, read);
    if (head) *head = start;
    if (start.size() < std::min<qint64>(entry.size, filetype::HEAD)) return State::Damaged; // unreadable, or cut off

    // Zeros mean an SSD threw it away, and the tag that CoolPilot wiped it. A file may begin with zeros all the same,
    // so then its middle and end are looked at too. Not for every file: each look moves a hard disk's head.
    const auto empty = [](const QByteArray &block) {
        return block.count('\0') == block.size() || (block.size() >= WIPE_TAG_SIZE && hasWipeTag(block.constData()));
    };
    if (empty(start)) {
        const qint64 lastBlock = (entry.size - 1) / 4096 * 4096;
        if (empty(readFile(entry, lastBlock / 2 / 4096 * 4096, 4096, read)) &&
            empty(readFile(entry, lastBlock, 4096, read)))
            return State::Lost;
        if (start.count('\0') != start.size()) return State::Damaged; // partly wiped
    }
    if (overwritten) return State::Damaged;
    switch (filetype::fits(filetype::extensionOf(entry.name), start)) {
    case filetype::Fit::Yes: return State::Good;
    case filetype::Fit::No: return State::Damaged;
    case filetype::Fit::Unknown: break;
    }
    return State::Unknown;
}
