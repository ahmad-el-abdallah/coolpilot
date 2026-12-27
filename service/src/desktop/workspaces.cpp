#include "desktop/workspaces.h"

#include "base/failure.h"
#include "desktop/session.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>

namespace workspaces {

namespace {

const int SLOTS = 10;

// hyprctl -j <what>: the parsed answer, or an empty value when it failed
QJsonValue ask(uint uid, const QString &rundir, const QString &what) {
    const auto r = session::hyprctl(uid, rundir, {QStringLiteral("-j"), what});
    if (!r || r->exitCode != 0) return {};
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(r->out.toUtf8(), &err);
    if (err.error != QJsonParseError::NoError) return {};
    return doc.isArray() ? QJsonValue(doc.array()) : doc.isObject() ? QJsonValue(doc.object()) : QJsonValue();
}

QPair<uint, QString> needSession() {
    const auto found = session::findHyprland();
    if (!found) throw Failure{QStringLiteral("no Hyprland session found")};
    return *found;
}

void dispatch(const QPair<uint, QString> &s, const QString &expr) {
    // this Hyprland's `dispatch` takes a Lua expression, not the classic comma-separated form (docs/gotchas.md, 6)
    const auto r = session::hyprctl(s.first, s.second, {QStringLiteral("dispatch"), expr});
    if (!r || r->exitCode != 0) throw Failure{QStringLiteral("hyprctl dispatch failed")};
}

} // namespace

QJsonObject describe() {
    const auto found = session::findHyprland();
    if (!found) return {{"available", false}, {"workspaces", QJsonArray()}};
    const uint uid = found->first;
    const QString rundir = found->second;
    QHash<qint64, QJsonObject> known;
    for (const QJsonValue &w : ask(uid, rundir, QStringLiteral("workspaces")).toArray())
        if (w.isObject() && w.toObject().contains(QStringLiteral("id")))
            known.insert(w.toObject()["id"].toInteger(), w.toObject());
    const QJsonArray clients = ask(uid, rundir, QStringLiteral("clients")).toArray();
    qint64 activeId = -1;
    for (const QJsonValue &m : ask(uid, rundir, QStringLiteral("monitors")).toArray())
        if (m.toObject()["focused"].toBool(false)) {
            activeId = m.toObject()["activeWorkspace"].toObject()["id"].toInteger(-1);
            break;
        }
    QJsonArray out;
    for (int n = 1; n <= SLOTS; ++n) {
        QJsonArray windows;
        for (const QJsonValue &cv : clients) {
            const QJsonObject c = cv.toObject();
            if (c["workspace"].toObject()["id"].toInteger(-1) != n) continue;
            QString title = c["title"].toString();
            if (title.isEmpty()) title = c["class"].toString();
            windows.append(QJsonObject{{"address", c["address"]},
                                       {"title", title},
                                       {"class", c["class"]},
                                       {"floating", c["floating"].toBool(false)}});
        }
        const bool has = known.contains(n);
        out.append(QJsonObject{{"id", n},
                               {"monitor", has ? known[n]["monitor"] : QJsonValue(QJsonValue::Null)},
                               {"active", n == activeId},
                               {"windows", windows}});
    }
    return {{"available", true}, {"workspaces", out}};
}

QJsonObject switchTo(qint64 workspace) {
    if (workspace < 1 || workspace > SLOTS) throw Failure{QStringLiteral("workspace must be 1-%1").arg(SLOTS)};
    dispatch(needSession(), QStringLiteral("hl.dsp.focus({workspace=\"%1\"})").arg(workspace));
    return describe();
}

QJsonObject move(const QString &address, qint64 workspace, bool follow) {
    if (workspace < 1 || workspace > SLOTS) throw Failure{QStringLiteral("workspace must be 1-%1").arg(SLOTS)};
    static const QRegularExpression addr(QStringLiteral("^0x[0-9a-fA-F]+$"));
    if (!addr.match(address).hasMatch()) throw Failure{QStringLiteral("invalid window address")};
    const auto s = needSession();
    // window="address:<addr>" is the selector: a bare address= field is silently ignored by Hyprland
    dispatch(s, QStringLiteral("hl.dsp.window.move({workspace=\"%1\", follow=%2, window=\"address:%3\"})")
                    .arg(workspace)
                    .arg(follow ? QStringLiteral("true") : QStringLiteral("false"), address));
    return describe();
}

} // namespace workspaces
