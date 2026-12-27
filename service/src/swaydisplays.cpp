// Sway: applied live with swaymsg, and kept in a marked block of ~/.config/sway/config (a port of display_backends/sway_displays.py).
// Sway can't duplicate a display by itself. wl-mirror does it, if it's installed: a full-screen window on the second display that shows the first one.
#include "displaybackends.h"

#include "pyformat.h"
#include "session.h"
#include "userfiles.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <algorithm>

namespace displays {

namespace {

const QString BEGIN = QStringLiteral("# BEGIN COOLPILOT DISPLAYS (managed by CoolPilot - edits only this block) #");
const QString END = QStringLiteral("# END COOLPILOT DISPLAYS #");
const QString SYSTEM_CONFIG = QStringLiteral("/etc/sway/config");
const QString MIRROR_TAG = QStringLiteral("coolpilot-mirror");

// Sway counts rotation clockwise, everything else here counterclockwise
QString rotation(int transform) {
    static const QStringList names{QStringLiteral("normal"), QStringLiteral("270"), QStringLiteral("180"), QStringLiteral("90")};
    return names.value(transform);
}

QJsonArray outputs(const Desktop &s) {
    QJsonArray out;
    const QString text = output(s, {QStringLiteral("swaymsg"), QStringLiteral("-t"), QStringLiteral("get_outputs"), QStringLiteral("-r")}).value_or(QString());
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(text.toUtf8(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isArray()) return out;
    for (const QJsonValue &v : doc.array())
        if (!py::truthy(v.toObject()["non_desktop"])) out.append(v);
    return out;
}

// (the user's own config file, its text): without one the user gets the system's, so start from that, or they'd lose every shortcut
QPair<QString, QString> configText(const Desktop &s) {
    const QString path = QDir(session::home(s.uid)).filePath(QStringLiteral(".config/sway/config"));
    if (const auto own = userFiles::read(path, s.uid)) return {path, *own};
    QFile f(SYSTEM_CONFIG);   // the system's own file: read as root
    if (f.open(QIODevice::ReadOnly)) return {path, QString::fromUtf8(f.readAll())};
    return {path, QString()};
}

// {copy: source} for the wl-mirror windows we started, from our own block
QHash<QString, QString> mirrors(const Desktop &s) {
    QHash<QString, QString> out;
    const QRegularExpression block(QRegularExpression::escape(BEGIN) + QStringLiteral("(.*?)") + QRegularExpression::escape(END), QRegularExpression::DotMatchesEverythingOption);
    const auto b = block.match(configText(s).second);
    if (!b.hasMatch()) return out;
    static const QRegularExpression line(QStringLiteral("^exec .*wl-mirror .*--fullscreen-output (\\S+) (\\S+)$"), QRegularExpression::MultilineOption);
    auto it = line.globalMatch(b.captured(1));
    while (it.hasNext()) {
        const auto m = it.next();
        out.insert(m.captured(1), m.captured(2));
    }
    return out;
}

QList<Monitor> readMonitors(const Desktop &s) {
    const QHash<QString, QString> copies = mirrors(s);
    QList<Monitor> out;
    for (const QJsonValue &v : outputs(s)) {
        const QJsonObject o = v.toObject();
        QStringList modes;
        for (const QJsonValue &mv : o["modes"].toArray()) {
            const QJsonObject m = mv.toObject();
            modes.append(QStringLiteral("%1x%2@%3Hz").arg(m["width"].toInteger()).arg(m["height"].toInteger()).arg(fixed2(m["refresh"].toDouble() / 1000)));
        }
        const QJsonObject now = o["current_mode"].toObject();
        QString transformText = py::truthy(o["transform"]) ? py::str(o["transform"]) : QStringLiteral("normal");
        transformText.replace(QStringLiteral("flipped-"), QString());
        const int turned = transformText == QLatin1String("90") ? 3 : transformText == QLatin1String("180") ? 2 : transformText == QLatin1String("270") ? 1 : 0;
        QStringList parts;
        for (const char *k : {"make", "model", "serial"}) parts.append(py::truthy(o[QLatin1String(k)]) ? py::str(o[QLatin1String(k)]) : QString());
        const double refresh = now["refresh"].toDouble() / 1000;
        const QJsonObject rect = o["rect"].toObject();
        const bool active = py::truthy(o["active"]);
        QJsonArray modeList;
        for (const QString &m : modes) modeList.append(m);
        out.append({{"name", o["name"]}, {"description", parts.join(QLatin1Char(' ')).trimmed()}, {"make", o["make"].isUndefined() ? QJsonValue(QJsonValue::Null) : o["make"]},
                    {"model", o["model"].isUndefined() ? QJsonValue(QJsonValue::Null) : o["model"]},
                    {"width", now["width"].toInteger(0)}, {"height", now["height"].toInteger(0)},
                    {"refresh_rate", refresh != 0 ? QJsonValue(refresh) : QJsonValue(QJsonValue::Null)},
                    {"x", rect["x"]}, {"y", rect["y"]}, {"scale", o["scale"].toDouble(0) > 0 ? o["scale"].toDouble() : 1.0},
                    {"transform", turned}, {"focused", py::truthy(o["focused"])}, {"disabled", !active},
                    {"mirror_of", active && copies.contains(o["name"].toString()) ? QJsonValue(copies.value(o["name"].toString())) : QJsonValue(QJsonValue::Null)},
                    {"available_modes", modeList}});
    }
    return out;
}

QStringList commands(const displayLayout::Layout &layout) {
    QStringList out;
    for (const auto &m : layout) {
        if (!m.enabled) {
            out.append(QStringLiteral("output %1 disable").arg(m.name));
            continue;
        }
        // a copy keeps a place of its own, past the others: two outputs on one spot confuse the mouse
        const int x = m.mirrorOf.isEmpty() ? m.x : 30000, y = m.mirrorOf.isEmpty() ? m.y : 30000;
        out.append(QStringLiteral("output %1 enable mode %2 position %3 %4 scale %5 transform %6").arg(m.name, m.mode).arg(x).arg(y).arg(scaleText(m.scale), rotation(m.transform)));
    }
    return out;
}

QStringList mirrorCommand(const displayLayout::Item &m) {
    return {QStringLiteral("wl-mirror"), QStringLiteral("--title"), MIRROR_TAG, QStringLiteral("--fullscreen-output"), m.name, m.mirrorOf};
}

void apply(const Desktop &s, const displayLayout::Layout &layout) {
    displayLayout::Layout copies;
    for (const auto &m : layout)
        if (!m.mirrorOf.isEmpty()) copies.append(m);
    if (!copies.isEmpty() && !onPath(QStringLiteral("wl-mirror")))
        throw DisplayError{QStringLiteral("Sway needs the program wl-mirror to duplicate a display: install the package wl-mirror and try again")};
    run(s, {QStringLiteral("pkill"), QStringLiteral("-u"), QString::number(s.uid), QStringLiteral("-f"), QStringLiteral("wl-mirror --title ") + MIRROR_TAG});
    // turn displays on before turning any off, so there is always one
    QStringList sorted = commands(layout);
    std::stable_sort(sorted.begin(), sorted.end(), [](const QString &a, const QString &b) { return !a.endsWith(QStringLiteral("disable")) && b.endsWith(QStringLiteral("disable")); });
    for (const QString &c : sorted) {
        const auto r = run(s, {QStringLiteral("swaymsg"), c});
        if (!r || r->exitCode != 0) {
            const QString said = r ? (!r->out.isEmpty() ? r->out : r->err).trimmed() : QString();
            throw DisplayError{QStringLiteral("Sway refused it: %1").arg(said.isEmpty() ? QStringLiteral("no answer") : said)};
        }
    }
    QString main;
    for (const auto &m : layout)
        if (m.primary) {
            main = m.name;
            break;
        }
    for (const auto &m : copies) start(s, mirrorCommand(m));
    if (!main.isEmpty() && copies.isEmpty()) run(s, {QStringLiteral("swaymsg"), QStringLiteral("focus output %1").arg(main)});

    auto [path, text] = configText(s);
    QString body;
    for (const QString &c : commands(layout)) body += c + QLatin1Char('\n');
    for (const auto &m : copies) body += QStringLiteral("exec ") + mirrorCommand(m).join(QLatin1Char(' ')) + QLatin1Char('\n');
    const QString block = BEGIN + QLatin1Char('\n') + body + END + QLatin1Char('\n');
    const QRegularExpression pattern(QRegularExpression::escape(BEGIN) + QStringLiteral(".*?") + QRegularExpression::escape(END) + QStringLiteral("\\n?"),
                                     QRegularExpression::DotMatchesEverythingOption);
    try {
        if (!pattern.match(text).hasMatch()) {
            if (QFileInfo::exists(path)) userFiles::backUp(path, s.uid);
            text += (text.isEmpty() || text.endsWith(QLatin1Char('\n')) ? QString() : QStringLiteral("\n")) + QStringLiteral("\n") + block;
        } else {
            QString replaced;
            qsizetype last = 0;
            auto it = pattern.globalMatch(text);
            while (it.hasNext()) {
                const auto m = it.next();
                replaced += text.mid(last, m.capturedStart() - last) + block;
                last = m.capturedEnd();
            }
            text = replaced + text.mid(last);
        }
        userFiles::write(path, text, s.uid);
    } catch (const userFiles::FileFailure &e) {
        throw DisplayError{QStringLiteral("applied, but it couldn't be saved in %1 (%2)").arg(path, e.reason.isEmpty() ? e.message : e.reason)};
    }
}

}  // namespace

const Backend sway{{QStringLiteral("Sway"), true, false, false, false}, readMonitors, apply};

}  // namespace displays
