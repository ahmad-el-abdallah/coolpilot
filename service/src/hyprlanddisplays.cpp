// Hyprland, with a Lua config (0.55 and later, Omarchy) or the older hyprland.conf (a port of display_backends/hyprland_displays.py).
// The arrangement is written as a marked block in the user's config and Hyprland is told to reload; if it then reports a new error, the old file
// comes back. Only the block is ever touched. Omarchy has a display panel and shortcuts of its own, which load after monitors.lua and win:
// after applying here their saved choice for these monitors is dropped, so whichever of the two was used last counts.
#include "displaybackends.h"

#include "pyformat.h"
#include "session.h"
#include "userfiles.h"

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QSet>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <cstdio>
#include <cstdlib>

namespace displays {

namespace {

const QString BEGIN = QStringLiteral("-- BEGIN COOLPILOT MONITORS (managed by CoolPilot - edits only this block) --");
const QString END = QStringLiteral("-- END COOLPILOT MONITORS --");
const QString CONF_BEGIN = QStringLiteral("# BEGIN COOLPILOT MONITORS (managed by CoolPilot - edits only this block) #");
const QString CONF_END = QStringLiteral("# END COOLPILOT MONITORS #");
// Omarchy's switches for "laptop screen off" and "mirror the laptop screen"
const QStringList OMARCHY_SWITCHES{QStringLiteral("internal-monitor-disable.lua"), QStringLiteral("internal-monitor-mirror.lua")};

// The text Hyprland printed, or none if it failed
std::optional<QString> ctl(const Desktop &s, const QStringList &args) {
    const auto r = session::hyprctl(s.uid, s.rundir, args);
    if (!r || r->exitCode != 0) return std::nullopt;
    return r->out;
}

QJsonValue orNull(const QJsonValue &v) { return v.isUndefined() ? QJsonValue(QJsonValue::Null) : v; }

QList<Monitor> readMonitors(const Desktop &s) {
    QList<Monitor> out;
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(ctl(s, {QStringLiteral("-j"), QStringLiteral("monitors"), QStringLiteral("all")}).value_or(QString()).toUtf8(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isArray()) return out;
    const QJsonArray live = doc.array();
    // mirrorOf is the *number* of the other monitor, not its name
    QHash<QString, QJsonValue> names;
    for (const QJsonValue &v : live) names.insert(py::str(v.toObject().value(QStringLiteral("id"))), orNull(v.toObject().value(QStringLiteral("name"))));
    for (const QJsonValue &v : live) {
        const QJsonObject m = v.toObject();
        QJsonValue mirror = m.value(QStringLiteral("mirrorOf"));
        if (mirror.isUndefined() || mirror.isNull() || (mirror.isString() && (mirror.toString() == QLatin1String("none") || mirror.toString().isEmpty())))
            mirror = QJsonValue::Null;
        else if (names.contains(py::str(mirror))) mirror = names.value(py::str(mirror));
        if (m.value(QStringLiteral("name")).toString() == QLatin1String("FALLBACK")) continue;   // Hyprland's stand-in when no real screen is on
        const qint64 transform = m.value(QStringLiteral("transform")).toInteger(0);
        out.append({{"name", orNull(m["name"])}, {"description", orNull(m["description"])}, {"make", orNull(m["make"])}, {"model", orNull(m["model"])},
                    {"width", orNull(m["width"])}, {"height", orNull(m["height"])}, {"refresh_rate", orNull(m["refreshRate"])},
                    {"x", orNull(m["x"])}, {"y", orNull(m["y"])}, {"scale", m.contains(QStringLiteral("scale")) ? m["scale"] : QJsonValue(1.0)},
                    {"transform", static_cast<int>(((transform % 4) + 4) % 4)}, {"focused", py::truthy(m["focused"])},
                    {"disabled", py::truthy(m["disabled"])}, {"mirror_of", mirror},
                    {"available_modes", m["availableModes"].isArray() ? m["availableModes"] : QJsonValue(QJsonArray())}});
    }
    return out;
}

QString homeOf(const Desktop &s) { return session::home(s.uid); }
QString readText(const QString &path, uint uid) { return userFiles::read(path, uid).value_or(QString()); }

struct ConfigFile {
    QString path;
    bool lua;
};

// The file to write the block in, and whether it's Lua
ConfigFile configFile(const Desktop &s) {
    const QString folder = QDir(homeOf(s)).filePath(QStringLiteral(".config/hypr"));
    const QString main = folder + QStringLiteral("/hyprland.lua"), monitors = folder + QStringLiteral("/monitors.lua");
    if (!QFileInfo::exists(main) && QFileInfo::exists(folder + QStringLiteral("/hyprland.conf"))) return {folder + QStringLiteral("/hyprland.conf"), false};
    static const QRegularExpression loads(QStringLiteral("^[^-\\n]*(require|dofile).*monitors"), QRegularExpression::MultilineOption);
    if (QFileInfo::exists(main) && !loads.match(readText(main, s.uid)).hasMatch()) return {main, true};   // nothing loads monitors.lua here
    return {monitors, true};
}

QString hz(const QString &mode) { return mode.endsWith(QStringLiteral("Hz")) ? mode.chopped(2) : mode; }

// round(scale, 6) as Python writes it
QString scaleText(double scale) {
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.6f", scale);
    return py::floatRepr(std::strtod(buf, nullptr));
}

QString luaLines(const displayLayout::Layout &layout) {
    QString out;
    for (const auto &m : layout) {
        if (!m.enabled) {
            // not `mode = "disable"` as in hyprland.conf: the Lua binding refuses that
            out += QStringLiteral("hl.monitor({ output = \"%1\", disabled = true })\n").arg(m.name);
            continue;
        }
        // `disabled = false` has to be said: Hyprland remembers it from before otherwise
        const QString extra = m.mirrorOf.isEmpty() ? QString() : QStringLiteral(", mirror = \"%1\"").arg(m.mirrorOf);
        out += QStringLiteral("hl.monitor({ output = \"%1\", disabled = false, mode = \"%2\", position = \"%3x%4\", scale = %5, transform = %6%7 })\n")
                   .arg(m.name, hz(m.mode)).arg(m.x).arg(m.y).arg(scaleText(m.scale)).arg(m.transform).arg(extra);
        if (m.primary) out += QStringLiteral("hl.config({ cursor = { default_monitor = \"%1\" } })\n").arg(m.name);
    }
    return out;
}

QString confLines(const displayLayout::Layout &layout) {
    QString out;
    for (const auto &m : layout) {
        if (!m.enabled) {
            out += QStringLiteral("monitor = %1, disable\n").arg(m.name);
            continue;
        }
        const QString extra = m.mirrorOf.isEmpty() ? QString() : QStringLiteral(", mirror, %1").arg(m.mirrorOf);
        out += QStringLiteral("monitor = %1, %2, %3x%4, %5, transform, %6%7\n").arg(m.name, hz(m.mode)).arg(m.x).arg(m.y).arg(scaleText(m.scale)).arg(m.transform).arg(extra);
        if (m.primary) out += QStringLiteral("cursor:default_monitor = %1\n").arg(m.name);
    }
    return out;
}

// Python's str.splitlines for the line ends that appear in these files
QStringList splitLines(const QString &text) {
    QStringList lines;
    QString cur;
    for (int i = 0; i < text.size(); ++i) {
        const QChar c = text[i];
        if (c == QLatin1Char('\n') || c == QLatin1Char('\r')) {
            if (c == QLatin1Char('\r') && i + 1 < text.size() && text[i + 1] == QLatin1Char('\n')) ++i;
            lines.append(cur);
            cur.clear();
        } else {
            cur += c;
        }
    }
    if (!cur.isEmpty()) lines.append(cur);
    return lines;
}

using Change = QPair<QString, std::optional<QString>>;   // file, and its new text (none: delete it)

// What to change so that Omarchy doesn't override the block
QList<Change> withoutOmarchysChoice(const Desktop &s, const QList<Monitor> &live) {
    QList<Change> changes;
    const QString state = QDir(homeOf(s)).filePath(QStringLiteral(".local/state/omarchy"));
    for (const QString &f : OMARCHY_SWITCHES) {
        const QString p = state + QStringLiteral("/toggles/hypr/") + f;
        if (QFileInfo(p).isFile()) changes.append({p, std::nullopt});
    }
    const QString settings = state + QStringLiteral("/monitors/settings");
    const QString text = readText(settings, s.uid);
    if (!text.isEmpty()) {
        // each line ends with the monitor's identity: its name in the workspaces file, else its description
        QSet<QString> ours, liveNames;
        for (const Monitor &m : live) {
            ours.insert(py::str(m["description"]));
            ours.insert(py::str(m["name"]));
            liveNames.insert(py::str(m["name"]));
        }
        for (const QString &line : splitLines(readText(state + QStringLiteral("/monitors/workspaces"), s.uid))) {
            const QStringList parts = line.split(QLatin1Char('\t'));
            if (parts.size() >= 3 && liveNames.contains(parts[1])) ours.insert(parts[2]);
        }
        QString kept;
        for (const QString &line : splitLines(text))
            if (!ours.contains(line.split(QLatin1Char('\t')).last())) kept += line + QLatin1Char('\n');
        if (kept != text) changes.append({settings, kept});
    }
    return changes;
}

void writeChange(const QString &path, const std::optional<QString> &text, uint uid) {
    if (!text) userFiles::remove(path, uid);
    else userFiles::write(path, *text, uid);
}

void apply(const Desktop &s, const displayLayout::Layout &layout) {
    const ConfigFile file = configFile(s);
    const QString begin = file.lua ? BEGIN : CONF_BEGIN, end = file.lua ? END : CONF_END;
    const QString body = file.lua ? luaLines(layout) : confLines(layout);
    const QString errorsBefore = ctl(s, {QStringLiteral("configerrors")}).value_or(QString()).trimmed();
    const QString text = readText(file.path, s.uid);
    const QString block = begin + QLatin1Char('\n') + body + end + QLatin1Char('\n');
    const QRegularExpression pattern(QRegularExpression::escape(begin) + QStringLiteral(".*?") + QRegularExpression::escape(end) + QStringLiteral("\\n?"),
                                     QRegularExpression::DotMatchesEverythingOption);
    const bool firstTime = !pattern.match(text).hasMatch();
    QString newText;
    if (firstTime) {
        newText = text + (!text.isEmpty() && !text.endsWith(QLatin1Char('\n')) ? QStringLiteral("\n") : QString()) + (!text.isEmpty() ? QStringLiteral("\n") : QString()) + block;
    } else {
        qsizetype last = 0;   // every block, each replaced by the new one (not by regex replacement: a backslash in it would mean something)
        auto it = pattern.globalMatch(text);
        while (it.hasNext()) {
            const auto m = it.next();
            newText += text.mid(last, m.capturedStart() - last) + block;
            last = m.capturedEnd();
        }
        newText += text.mid(last);
    }

    QList<Change> changes{{file.path, newText}};
    if (file.lua) changes += withoutOmarchysChoice(s, readMonitors(s));
    QList<Change> before;
    for (const Change &c : changes) before.append({c.first, QFileInfo::exists(c.first) ? std::optional<QString>(readText(c.first, s.uid)) : std::nullopt});
    try {
        if (firstTime && before.first().second) userFiles::backUp(file.path, s.uid);   // the user's own file, once, before the first block goes in
        for (const Change &c : changes) writeChange(c.first, c.second, s.uid);
    } catch (const userFiles::FileFailure &e) {
        throw DisplayError{QStringLiteral("couldn't write %1 (%2)").arg(QFileInfo(file.path).fileName(), e.reason.isEmpty() ? e.message : e.reason)};
    }

    const bool reloaded = ctl(s, {QStringLiteral("reload")}).has_value();
    const QString errors = reloaded ? ctl(s, {QStringLiteral("configerrors")}).value_or(QString()).trimmed() : QString();
    if (!reloaded || (!errors.isEmpty() && errors != errorsBefore)) {
        for (const Change &c : before) writeChange(c.first, c.second, s.uid);
        ctl(s, {QStringLiteral("reload")});
        throw DisplayError{QStringLiteral("that arrangement has a problem, so it wasn't applied - your previous %1 was restored (%2)")
                               .arg(QFileInfo(file.path).fileName(), errors.isEmpty() ? QStringLiteral("Hyprland did not reload") : errors)};
    }
}

}  // namespace

const Backend hyprland{{QStringLiteral("Hyprland"), true, false, false, false}, readMonitors, apply};

}  // namespace displays
