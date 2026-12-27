#pragma once
// What the service does to JSON values again and again.
#include <QJsonObject>
#include <QJsonValue>

#include <optional>

namespace json {

// A missing value as null: a key that isn't there must still be in the answer
inline QJsonValue orNull(const QJsonValue &v) { return v.isUndefined() ? QJsonValue(QJsonValue::Null) : v; }

template <typename T>
QJsonValue orNull(const std::optional<T> &v) {
    return v ? QJsonValue(*v) : QJsonValue(QJsonValue::Null);
}

// Empty text (or an empty object) as null
template <typename T>
QJsonValue nullIfEmpty(const T &v) {
    return v.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(v);
}

inline void merge(QJsonObject &into, const QJsonObject &from) {
    for (auto it = from.begin(); it != from.end(); ++it) into.insert(it.key(), it.value());
}

inline QJsonObject merged(QJsonObject base, const QJsonObject &over) {
    merge(base, over);
    return base;
}

}  // namespace json
