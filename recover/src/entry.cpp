#include "entry.h"

#include <QJsonArray>

QString stateId(Entry::State state) {
    switch (state) {
    case Entry::State::Good: return "good";
    case Entry::State::Unknown: return "unknown";
    case Entry::State::Damaged: return "damaged";
    case Entry::State::Lost: break;
    }
    return "lost";
}

qint64 Entry::place() const { return runs.isEmpty() || compressedId ? -1 : runs.first().from; }

QJsonObject Entry::toJson() const {
    QJsonArray pieces;
    for (const Run &r : runs) pieces << r.from << r.length;
    QJsonObject o{{"name", name},   {"folder", folder}, {"size", size},    {"time", time}, {"state", stateId(state)},
                  {"named", named}, {"runs", pieces},   {"volume", volume}};
    if (!inlined.isEmpty()) o["inlined"] = QString::fromLatin1(inlined.toBase64());
    if (compressedId) o["compressedId"] = compressedId;
    return o;
}

Entry Entry::fromJson(const QJsonObject &o) {
    Entry e;
    e.name = o["name"].toString();
    e.folder = o["folder"].toString();
    e.size = o["size"].toInteger();
    e.time = o["time"].toInteger();
    const QString s = o["state"].toString();
    e.state = s == "good" ? State::Good : s == "damaged" ? State::Damaged : s == "lost" ? State::Lost : State::Unknown;
    e.named = o["named"].toBool();
    const QJsonArray pieces = o["runs"].toArray();
    for (int i = 0; i + 1 < pieces.size(); i += 2) e.runs << Run{pieces[i].toInteger(), pieces[i + 1].toInteger()};
    e.inlined = QByteArray::fromBase64(o["inlined"].toString().toLatin1());
    e.volume = o["volume"].toInteger();
    e.compressedId = o["compressedId"].toInteger();
    return e;
}
