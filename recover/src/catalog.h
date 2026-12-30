#pragma once

#include "entry.h"

#include <QHash>
#include <QJsonArray>
#include <QVector>

// Everything the scans found, as one list. A file has a number, its place in the list plus one, which never changes.
class Catalog {
public:
    // Which ones: `text` in the name or folder, a kind ("photo") and a state ("good", or "usable" for all but lost).
    struct Filter {
        QString text, kind, state;
        static Filter fromJson(const QJsonObject &json);
    };
    static constexpr int MOST = 500000;

    void clear();
    void add(const Entry &entry);
    // From its contents. Nothing is added when a file that is already listed begins at the same place and looks whole;
    // when that one is damaged, this one takes its name.
    void addCarved(Entry entry);

    int size() const { return int(m_entries.size()); }
    bool full() const { return m_entries.size() >= MOST; }
    const Entry *at(int number) const;
    QVector<int> matching(const Filter &filter) const;
    // One page for the window: {total, bytes, items}
    QJsonObject page(const Filter &filter, const QString &sort, int from, int count) const;
    QJsonObject counts() const;

private:
    QVector<Entry> m_entries;
    QHash<qint64, int> m_byPlace;
    QHash<QString, qint64> m_states, m_kinds;
};
