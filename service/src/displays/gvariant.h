#pragma once
// What `gdbus call` prints (GVariant text) as JSON values:
// the type words and `<...>` wrappers are dropped, `true` and `false` become booleans, and what is left is read as a Python literal
// (tuples and lists become arrays, dictionaries objects). None when it can't be read.
#include <QJsonValue>
#include <QString>

#include <optional>

namespace gvariant {

std::optional<QJsonValue> parse(const QString &text);

}  // namespace gvariant
