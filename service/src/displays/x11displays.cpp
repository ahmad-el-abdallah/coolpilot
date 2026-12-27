// Any X11 desktop without a display service of its own to ask (XFCE, Cinnamon, MATE, i3, ...), with xrandr.
// X11 has no scale per monitor, and forgets the arrangement at logout: CoolPilot puts it back (see monitors::restore).
#include "displays/displaybackends.h"
#include "displays/displaylayout.h"

#include <QJsonArray>
#include <QRegularExpression>

#include <algorithm>

namespace displays {

namespace {

QString rotation(int transform) {
    static const QStringList names{QStringLiteral("normal"), QStringLiteral("left"), QStringLiteral("inverted"),
                                   QStringLiteral("right")};
    return names.value(transform);
}

// Python's str.splitlines for what xrandr prints
QStringList lines(const QString &text) {
    QStringList out = text.split(QLatin1Char('\n'));
    if (!out.isEmpty() && out.last().isEmpty()) out.removeLast();
    for (QString &l : out) l.remove(QLatin1Char('\r'));
    return out;
}

QList<Monitor> readMonitors(const Desktop &s) {
    static const QRegularExpression head(QStringLiteral(
        "^(\\S+) connected( primary)?(?: (\\d+)x(\\d+)\\+(-?\\d+)\\+(-?\\d+))?(?: (left|inverted|right))?"));
    static const QRegularExpression modeRe(QStringLiteral("^\\s+(\\d+)x(\\d+)\\s+(.*)$"));
    static const QRegularExpression rateRe(QStringLiteral("(\\d+\\.\\d+)(\\*?)"));
    QList<Monitor> out;
    int current = -1;
    QList<QStringList> modes; // per output, in step with `out`
    QList<QJsonObject> scales;
    for (const QString &line :
         lines(output(s, {QStringLiteral("xrandr"), QStringLiteral("--query")}).value_or(QString()))) {
        const auto h = head.match(line);
        if (h.hasMatch()) {
            const QString turned = h.captured(7);
            out.append({{"name", h.captured(1)},
                        {"description", h.captured(1)},
                        {"make", QJsonValue::Null},
                        {"model", QJsonValue::Null},
                        {"width", 0},
                        {"height", 0},
                        {"refresh_rate", QJsonValue::Null},
                        {"x", h.captured(5).isEmpty() ? 0 : h.captured(5).toInt()},
                        {"y", h.captured(6).isEmpty() ? 0 : h.captured(6).toInt()},
                        {"scale", 1.0},
                        {"transform", turned == QLatin1String("left")       ? 1
                                      : turned == QLatin1String("inverted") ? 2
                                      : turned == QLatin1String("right")    ? 3
                                                                            : 0},
                        {"focused", false},
                        {"disabled", h.captured(3).isEmpty()},
                        {"primary", !h.captured(2).isEmpty()},
                        {"mirror_of", QJsonValue::Null}});
            modes.append(QStringList());
            scales.append(QJsonObject());
            current = static_cast<int>(out.size()) - 1;
        } else if (!line.isEmpty() && !line[0].isSpace()) {
            current = -1; // a disconnected output, or the "Screen 0" line
        } else if (current >= 0 && modeRe.match(line).hasMatch()) {
            const auto m = modeRe.match(line);
            auto it = rateRe.globalMatch(m.captured(3));
            while (it.hasNext()) {
                const auto r = it.next();
                modes[current].append(QStringLiteral("%1x%2@%3Hz").arg(m.captured(1), m.captured(2), r.captured(1)));
                if (!r.captured(2).isEmpty()) {
                    out[current]["width"] = m.captured(1).toInt();
                    out[current]["height"] = m.captured(2).toInt();
                    out[current]["refresh_rate"] = r.captured(1).toDouble();
                }
            }
            scales[current][QStringLiteral("%1x%2").arg(m.captured(1), m.captured(2))] = QJsonArray{1.0};
        }
    }
    for (int i = 0; i < out.size(); ++i) {
        out[i]["available_modes"] = QJsonArray::fromStringList(modes[i]);
        out[i]["scales"] = scales[i];
    }
    // two outputs on the same spot show the same picture
    QList<int> shown;
    for (int i = 0; i < out.size(); ++i)
        if (!out[i]["disabled"].toBool()) shown.append(i);
    std::stable_sort(shown.begin(), shown.end(),
                     [&](int a, int b) { return out[a]["primary"].toBool() && !out[b]["primary"].toBool(); });
    for (int i = 0; i < shown.size(); ++i) {
        Monitor &m = out[shown[i]];
        QJsonValue mirror = QJsonValue::Null;
        for (int j = 0; j < i; ++j) {
            const Monitor &o = out[shown[j]];
            if (o["x"] == m["x"] && o["y"] == m["y"] && o["mirror_of"].isNull()) {
                mirror = o["name"];
                break;
            }
        }
        m["mirror_of"] = mirror;
    }
    return out;
}

void apply(const Desktop &s, const displayLayout::Layout &layout) {
    QStringList cmd{QStringLiteral("xrandr")};
    for (const auto &m : layout) {
        cmd += {QStringLiteral("--output"), m.name};
        if (!m.enabled) {
            cmd.append(QStringLiteral("--off"));
            continue;
        }
        QString mode = m.mode;
        if (mode.endsWith(QStringLiteral("Hz"))) mode.chop(2); // Python replaced "Hz" wherever it was
        const QStringList parts = mode.split(QLatin1Char('@'));
        cmd += {QStringLiteral("--mode"),   parts.value(0),
                QStringLiteral("--rate"),   parts.value(1),
                QStringLiteral("--pos"),    QStringLiteral("%1x%2").arg(m.x).arg(m.y),
                QStringLiteral("--rotate"), rotation(m.transform)};
        if (m.primary) cmd.append(QStringLiteral("--primary"));
    }
    const auto r = run(s, cmd);
    if (!r || r->exitCode != 0)
        throw DisplayError{
            QStringLiteral("xrandr refused it: %1").arg(r ? r->err.trimmed() : QStringLiteral("no answer"))};
}

} // namespace

const Backend x11{{QStringLiteral("X11"), false, false, false, true}, readMonitors, apply};

} // namespace displays
