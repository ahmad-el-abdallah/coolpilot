#include "catalog.h"

#include "filetype.h"

#include <algorithm>

Catalog::Filter Catalog::Filter::fromJson(const QJsonObject &o) {
    return {o["text"].toString().trimmed(), o["kind"].toString(), o["state"].toString()};
}

void Catalog::clear() { *this = {}; }

void Catalog::add(const Entry &entry) {
    if (full()) return;
    m_entries << entry;
    if (entry.place() >= 0) m_byPlace.insert(entry.place(), int(m_entries.size()));
    ++m_states[stateId(entry.state)];
    if (entry.state != Entry::State::Lost) ++m_kinds[filetype::kindOf(filetype::extensionOf(entry.name))];
}

void Catalog::addCarved(Entry entry) {
    if (const Entry *known = at(m_byPlace.value(entry.place()))) {
        if (known->state == Entry::State::Good || known->state == Entry::State::Unknown) return;
        if (known->named && filetype::extensionOf(known->name) == filetype::extensionOf(entry.name)) {
            entry.name = known->name;
            entry.folder = known->folder;
            entry.time = known->time;
            entry.named = true;
        }
    }
    add(entry);
}

const Entry *Catalog::at(int number) const {
    return number >= 1 && number <= m_entries.size() ? &m_entries[number - 1] : nullptr;
}

QVector<int> Catalog::matching(const Filter &filter) const {
    QVector<int> numbers;
    for (int i = 0; i < m_entries.size(); ++i) {
        const Entry &e = m_entries[i];
        if (filter.state == "usable" ? e.state == Entry::State::Lost
                                     : !filter.state.isEmpty() && stateId(e.state) != filter.state)
            continue;
        if (!filter.kind.isEmpty() && filetype::kindOf(filetype::extensionOf(e.name)) != filter.kind) continue;
        if (!filter.text.isEmpty() && !e.name.contains(filter.text, Qt::CaseInsensitive) &&
            !e.folder.contains(filter.text, Qt::CaseInsensitive))
            continue;
        numbers << i + 1;
    }
    return numbers;
}

QJsonObject Catalog::page(const Filter &filter, const QString &sort, int from, int count) const {
    QVector<int> numbers = matching(filter);
    const auto by = [&](auto less) {
        std::stable_sort(numbers.begin(), numbers.end(),
                         [&](int a, int b) { return less(m_entries[a - 1], m_entries[b - 1]); });
    };
    if (sort == "size")
        by([](const Entry &a, const Entry &b) { return a.size > b.size; });
    else if (sort == "time")
        by([](const Entry &a, const Entry &b) { return a.time > b.time; });
    else if (sort == "name")
        by([](const Entry &a, const Entry &b) { return a.name.compare(b.name, Qt::CaseInsensitive) < 0; });
    qint64 bytes = 0;
    for (const int n : std::as_const(numbers)) bytes += m_entries[n - 1].size;
    QJsonArray items;
    for (qsizetype i = std::max(0, from); i < numbers.size() && items.size() < count; ++i) {
        const Entry &e = m_entries[numbers[i] - 1];
        items << QJsonObject{{"id", numbers[i]},
                             {"name", e.name},
                             {"folder", e.folder},
                             {"size", e.size},
                             {"time", e.time},
                             {"state", stateId(e.state)},
                             {"kind", filetype::kindOf(filetype::extensionOf(e.name))},
                             {"named", e.named}};
    }
    return {{"total", numbers.size()}, {"bytes", bytes}, {"items", items}};
}

QJsonObject Catalog::counts() const {
    QJsonObject kinds, states;
    for (auto it = m_kinds.begin(); it != m_kinds.end(); ++it) kinds[it.key()] = it.value();
    for (auto it = m_states.begin(); it != m_states.end(); ++it) states[it.key()] = it.value();
    return {{"total", m_entries.size()}, {"states", states}, {"kinds", kinds}, {"full", full()}};
}
