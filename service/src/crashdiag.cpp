#include "crashdiag.h"

#include "blackbox.h"
#include "pyformat.h"
#include "tools.h"

#include <QDateTime>
#include <QHash>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QStandardPaths>
#include <ctime>

namespace crashdiag {

namespace {

const QRegularExpression CLEAN_END(
    QStringLiteral("Journal stopped|Stopped target|Unmounted|powering down|Reached target (System )?(Shutdown|Power-Off|Reboot)|systemd-shutdown|Hibernat"),
    QRegularExpression::CaseInsensitiveOption);
const QRegularExpression BOOT_LINE(
    QStringLiteral("^\\s*(-?\\d+)\\s+([0-9a-f]{32})\\s+\\w{3},? (\\d{4}-\\d{2}-\\d{2} \\d{2}:\\d{2}:\\d{2}).*?\\w{3},? (\\d{4}-\\d{2}-\\d{2} \\d{2}:\\d{2}:\\d{2})"));

QHash<QString, QString> g_bootCache;  // how each finished boot ended: asked of the journal once

// journalctl --list-boots as objects {index, boot_id, first_entry, last_entry} (microseconds). JSON output needs systemd 251;
// older systemd only prints text.
QList<QJsonObject> listBoots() {
    if (const auto json = tools::run(QStringLiteral("journalctl"), {QStringLiteral("--list-boots"), QStringLiteral("-o"), QStringLiteral("json"), QStringLiteral("--no-pager")}, 15000)) {
        QJsonParseError err;
        const QJsonDocument doc = QJsonDocument::fromJson(json->toUtf8(), &err);
        if (err.error == QJsonParseError::NoError && doc.isArray()) {
            QList<QJsonObject> out;
            for (const QJsonValue &v : doc.array())
                if (v.isObject()) out.append(v.toObject());
            return out;
        }
    }
    const auto text = tools::run(QStringLiteral("journalctl"), {QStringLiteral("--list-boots"), QStringLiteral("--no-pager")}, 15000);
    if (!text) return {};
    QList<QJsonObject> out;
    for (const QString &line : text->split(QLatin1Char('\n'))) {
        const QRegularExpressionMatch m = BOOT_LINE.match(line);
        if (!m.hasMatch()) continue;
        const auto at = [](const QString &s) {  // local time, as Python's time.mktime
            const QDate d = QDate::fromString(s.left(10), QStringLiteral("yyyy-MM-dd"));
            const QTime t = QTime::fromString(s.mid(11), QStringLiteral("HH:mm:ss"));
            std::tm tm{};
            tm.tm_year = d.year() - 1900; tm.tm_mon = d.month() - 1; tm.tm_mday = d.day();
            tm.tm_hour = t.hour(); tm.tm_min = t.minute(); tm.tm_sec = t.second();
            tm.tm_isdst = -1;
            return static_cast<double>(std::mktime(&tm));
        };
        out.append({{"index", m.captured(1).toInt()}, {"boot_id", m.captured(2)}, {"first_entry", at(m.captured(3)) * 1e6}, {"last_entry", at(m.captured(4)) * 1e6}});
    }
    return out;
}

}  // namespace

QJsonArray crashHistory(int limit) {
    if (QStandardPaths::findExecutable(QStringLiteral("journalctl")).isEmpty()) return blackbox::bootsFromSamples(limit);
    const QList<QJsonObject> boots = listBoots();
    QJsonArray out;
    for (int i = std::max(0, static_cast<int>(boots.size()) - limit); i < boots.size(); ++i) {
        const QJsonObject &b = boots[i];
        const QString id = b["boot_id"].toString();
        const double start = b["first_entry"].toDouble(0) / 1e6, end = b["last_entry"].toDouble(0) / 1e6;
        QString ending;
        if (b["index"].isDouble() && b["index"].toInt() == 0) {
            ending = QStringLiteral("running");
        } else if (g_bootCache.contains(id)) {
            ending = g_bootCache[id];
        } else {
            const auto t = tools::run(QStringLiteral("journalctl"), {QStringLiteral("-b"), id, QStringLiteral("-n"), QStringLiteral("80"), QStringLiteral("-o"), QStringLiteral("cat"), QStringLiteral("--no-pager")}, 15000);
            ending = !t ? QStringLiteral("unknown") : CLEAN_END.match(*t).hasMatch() ? QStringLiteral("clean") : QStringLiteral("crash");
            g_bootCache[id] = ending;
        }
        out.prepend(QJsonObject{{"index", b["index"].isUndefined() ? QJsonValue(QJsonValue::Null) : b["index"]}, {"boot_id", b["boot_id"].isUndefined() ? QJsonValue(QJsonValue::Null) : b["boot_id"]},
                                {"start", start}, {"end", end}, {"ending", ending}, {"minutes", py::round((end - start) / 60, 1)}});
    }
    return out;
}

}  // namespace crashdiag
