#pragma once
// The part of a user's own config file that CoolPilot manages, between two marker lines. Everything outside it is the
// user's and never touched.
#include <QString>

#include <optional>

namespace markedBlock {

struct Markers {
    QString begin, end;
};

// The block with its markers, ready to be written
QString make(const Markers &markers, const QString &body);
bool isIn(const QString &text, const Markers &markers);
// What is between the markers of the first block, none without a block
std::optional<QString> body(const QString &text, const Markers &markers);
// Every block replaced by `replacement` (empty: taken out)
QString replaceAll(const QString &text, const Markers &markers, const QString &replacement);
// Every block replaced, or a new one added at the end after an empty line
QString put(const QString &text, const Markers &markers, const QString &body);

// The text before and after the first block; none without a block
struct Around {
    QString before, after;
};
std::optional<Around> around(const QString &text, const Markers &markers);

} // namespace markedBlock
