#include "displays/monitors.h"

#include "base/config.h"
#include "base/failure.h"
#include "base/jsonutil.h"
#include "base/pyformat.h"
#include "desktop/session.h"
#include "displays/displaybackends.h"
#include "displays/displaylayout.h"
#include "hardware/sysfs.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QThread>
#include <QTimer>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <optional>

namespace monitors {

namespace {

using displayLayout::Item;
using displayLayout::Layout;
using displayLayout::LayoutError;
using displays::Backend;
using displays::Desktop;
using displays::DisplayError;
using Mon = QJsonObject;
using Mons = QList<Mon>;

const int MAX_SAVED = 20;
const double MIN_SCALE = 0.5, MAX_SCALE = 5.0;
const qint64 MAX_POSITION = 1000000; // far beyond any screen

// COOLPILOT_DISPLAY_* replace the waits, for the tests (a real run never sets them)
double seconds(const char *name, double fallback) {
    bool ok = false;
    const double v = qEnvironmentVariable(name).toDouble(&ok);
    return ok && v >= 0 ? v : fallback;
}
double confirmSeconds() {
    static const double v = seconds("COOLPILOT_DISPLAY_CONFIRM_SECONDS", 15);
    return v;
}
double settleSeconds() {
    static const double v = seconds("COOLPILOT_DISPLAY_SETTLE_SECONDS", 4.0);
    return v;
}

double now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

double roundTo(double v, int digits) { // round(v, digits), the exact way
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.*f", digits, v);
    return std::strtod(buf, nullptr);
}

struct Pending {
    Layout undo, applied;
    double deadline = 0;
    QTimer *timer = nullptr;
};
std::optional<Pending> g_pending;

[[noreturn]] void fail(const QString &message) { throw Failure{message}; }

// ---- what is connected
struct Found {
    const Backend *backend;
    Desktop desktop;
};

Found found() {
    const auto f = displays::find();
    if (!f) fail(QStringLiteral("no desktop session found that CoolPilot can arrange displays on"));
    return {f->backend, f->desktop};
}

QJsonObject saved() {
    const QJsonValue v = config::get()["displays"];
    return v.isObject() ? v.toObject() : QJsonObject();
}

QString setKey(const Mons &monitors) {
    QStringList parts;
    for (const Mon &m : monitors)
        parts.append(py::str(m["name"]) + QLatin1Char('=') +
                     (py::truthy(m["description"]) ? py::str(m["description"]) : QString()));
    std::sort(parts.begin(), parts.end());
    return parts.join(QLatin1Char('|'));
}

bool nameOk(const QString &name) {
    static const QRegularExpression re(QStringLiteral("^[A-Za-z0-9_.:-]+$"));
    return re.match(name).hasMatch();
}

bool modeOk(const QString &mode) {
    static const QRegularExpression re(QStringLiteral("^(\\d+)x(\\d+)@([\\d.]+)(?:Hz)?$"));
    return re.match(mode).hasMatch();
}

QString trimmedPart(const QJsonValue &v) { return v.isString() ? v.toString().trimmed() : QString(); }

// {"1920x1080": [1, 1.25, ...], ...}: the scales each resolution of these modes can have
QJsonObject scalesBySize(const QStringList &modes) {
    QJsonObject scales;
    QList<QPair<int, int>> sizes;
    for (const QString &x : modes) {
        const auto p = displayLayout::parseMode(x);
        if (!sizes.contains({p.width, p.height})) sizes.append({p.width, p.height});
    }
    for (const auto &wh : sizes) {
        QJsonArray list;
        for (double v : displayLayout::scales(wh.first, wh.second)) list.append(v);
        scales[QStringLiteral("%1x%2").arg(wh.first).arg(wh.second)] = list;
    }
    return scales;
}

QString labelOf(const Mon &m) {
    if (displayLayout::isInternal(m["name"].toString())) return QStringLiteral("Laptop screen");
    QStringList parts;
    for (const QString &p : {trimmedPart(m["make"]), trimmedPart(m["model"])})
        if (!p.isEmpty()) parts.append(p);
    if (!parts.isEmpty()) return parts.join(QLatin1Char(' '));
    const QString description = py::truthy(m["description"]) ? py::str(m["description"]) : QString();
    return description.isEmpty() ? m["name"].toString() : description;
}

// The modes the backend reported that make sense; a virtual display has none, so the size it shows now is its only one
QStringList modesOf(const Mon &m) {
    QStringList modes;
    for (const QJsonValue &x : m["available_modes"].toArray())
        if (x.isString() && modeOk(x.toString())) modes.append(x.toString());
    if (modes.isEmpty() && py::truthy(m["width"])) {
        const double rate = py::truthy(m["refresh_rate"]) ? m["refresh_rate"].toDouble() : 60.0;
        modes.append(QStringLiteral("%1x%2@%3Hz")
                         .arg(m["width"].toInteger())
                         .arg(m["height"].toInteger())
                         .arg(displays::fixed2(rate)));
    }
    return modes;
}

// What the page needs to know about one monitor, from what the backend reported
void complete(Mon &m) {
    m["internal"] = displayLayout::isInternal(m["name"].toString());
    m["label"] = labelOf(m);
    m.remove(QStringLiteral("make"));
    m.remove(QStringLiteral("model"));
    const QStringList modes = modesOf(m);
    m["available_modes"] = QJsonArray::fromStringList(modes);
    std::optional<double> rate;
    if (m["refresh_rate"].isDouble()) rate = m["refresh_rate"].toDouble();
    std::optional<QString> mode;
    if (m["width"].isDouble())
        mode = displayLayout::closestMode(modes, static_cast<int>(m["width"].toInteger()),
                                          static_cast<int>(m["height"].toInteger()), rate);
    if (mode)
        m["mode"] = *mode;
    else
        m["mode"] = modes.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(modes.first());
    if (!m.contains(QStringLiteral("scales"))) m["scales"] = scalesBySize(modes);
}

// The name of the main display chosen last, on desktops that have none of their own (Hyprland, Sway)
std::optional<QString> chosenMain() {
    if (g_pending) {
        for (const Item &it : g_pending->applied)
            if (it.primary) return it.name;
        return std::nullopt;
    }
    const QJsonValue main = saved()["main"];
    return main.isString() ? std::optional<QString>(main.toString()) : std::nullopt;
}

// Exactly one of the displays that show something of their own is the main one
void markMain(Mons &monitors) {
    QList<int> showing;
    for (int i = 0; i < monitors.size(); ++i)
        if (!py::truthy(monitors[i]["disabled"]) && !py::truthy(monitors[i]["mirror_of"])) showing.append(i);
    const bool anyPrimary =
        std::any_of(showing.begin(), showing.end(), [&](int i) { return py::truthy(monitors[i]["primary"]); });
    if (!showing.isEmpty() && !anyPrimary) {
        const auto main = chosenMain();
        const auto at = std::find_if(showing.begin(), showing.end(),
                                     [&](int i) { return main && monitors[i]["name"].toString() == *main; });
        monitors[at != showing.end() ? *at : showing.first()]["primary"] = true;
    }
    for (int i = 0; i < monitors.size(); ++i)
        monitors[i]["primary"] = py::truthy(monitors[i]["primary"]) && showing.contains(i);
}

Mons readMonitors(const Backend &backend, const Desktop &s) {
    Mons monitors;
    for (const Mon &m : backend.read(s))
        if (nameOk(py::str(m["name"]))) monitors.append(m);
    std::stable_sort(monitors.begin(), monitors.end(), [](const Mon &a, const Mon &b) {
        const bool ia = displayLayout::isInternal(a["name"].toString()),
                   ib = displayLayout::isInternal(b["name"].toString());
        if (ia != ib) return ia; // the laptop's own screen first
        return a["name"].toString() < b["name"].toString();
    });
    int number = 0;
    for (Mon &m : monitors) {
        m["number"] = ++number;
        complete(m);
    }
    markMain(monitors);
    return monitors;
}

bool isScaled(const Backend &backend, const Mons &monitors) {
    if (monitors.isEmpty()) return true;
    return monitors.first().contains(QStringLiteral("scaled")) ? py::truthy(monitors.first()["scaled"])
                                                               : backend.traits.scaled;
}

QString modeOf(const QJsonValue &v) { return v.isString() ? v.toString() : QString(); }

Layout layoutOf(const Mons &monitors) {
    Layout out;
    for (const Mon &m : monitors) {
        Item it;
        it.name = m["name"].toString();
        it.enabled = !py::truthy(m["disabled"]);
        it.x = static_cast<int>(m["x"].toInteger());
        it.y = static_cast<int>(m["y"].toInteger());
        it.mode = modeOf(m["mode"]);
        it.scale = m["scale"].toDouble(1.0);
        it.transform = static_cast<int>(m["transform"].toInteger());
        it.primary = py::truthy(m["primary"]);
        it.mirrorOf = m["mirror_of"].isString() ? m["mirror_of"].toString() : QString();
        out.append(it);
    }
    return out;
}

QJsonArray layoutJson(const Layout &layout) {
    QJsonArray out;
    for (const Item &m : layout)
        out.append(QJsonObject{{"name", m.name},
                               {"enabled", m.enabled},
                               {"x", m.x},
                               {"y", m.y},
                               {"mode", json::nullIfEmpty(m.mode)},
                               {"scale", m.scale},
                               {"transform", m.transform},
                               {"primary", m.primary},
                               {"mirror_of", json::nullIfEmpty(m.mirrorOf)}});
    return out;
}

// ---- changing it
// A full layout from what the page sent: every field valid, whatever is missing taken from how it is now
Layout checked(const QJsonValue &itemsValue, const Mons &monitors) {
    if (!itemsValue.isArray() || itemsValue.toArray().isEmpty())
        fail(QStringLiteral("at least one monitor is required"));
    const QJsonArray items = itemsValue.toArray();
    for (const QJsonValue &v : items)
        if (!v.isObject()) fail(QStringLiteral("each monitor must be an object"));
    QHash<QString, int> known; // name -> index in monitors and layout
    for (int i = 0; i < monitors.size(); ++i) known.insert(monitors[i]["name"].toString(), i);
    Layout layout = layoutOf(monitors);
    bool anyPrimary = false;
    for (const QJsonValue &v : items) anyPrimary = anyPrimary || py::truthy(v.toObject()["primary"]);
    if (anyPrimary)
        for (Item &m : layout) m.primary = false;
    for (const QJsonValue &iv : items) {
        const QJsonObject item = iv.toObject();
        const QJsonValue nameV = item.value(QStringLiteral("name"));
        if (!nameV.isString() || !known.contains(nameV.toString()))
            fail(QStringLiteral("unknown monitor '%1'").arg(py::str(json::orNull(nameV))));
        const QString name = nameV.toString();
        const int index = known[name];
        const Mon &knownMon = monitors[index];
        Item &m = layout[index];
        const QJsonValue mirrorV =
            item.contains(QStringLiteral("mirror_of")) ? item["mirror_of"] : json::nullIfEmpty(m.mirrorOf);
        QString mirror;
        if (py::truthy(mirrorV)) {
            mirror = py::str(mirrorV);
            if (!mirrorV.isString() || !known.contains(mirror) || mirror == name)
                fail(QStringLiteral("unknown monitor to mirror '%1'").arg(py::str(mirrorV)));
        }
        m.mirrorOf = mirror;
        m.enabled =
            item.contains(QStringLiteral("enabled")) ? py::truthy(item["enabled"]) : (m.enabled || !mirror.isEmpty());
        m.primary = item.contains(QStringLiteral("primary")) ? py::truthy(item["primary"]) : m.primary;
        if (!m.enabled) m.mirrorOf.clear();
        const QJsonValue modeV = item.value(QStringLiteral("mode"));
        if (!(modeV.isUndefined() || modeV.isNull() ||
              (modeV.isString() && modeV.toString() == QLatin1String("preferred")))) {
            try {
                const auto asked = displayLayout::parseMode(py::str(modeV));
                QStringList offered;
                for (const QJsonValue &x : knownMon["available_modes"].toArray()) offered.append(x.toString());
                if (offered.isEmpty()) offered.append(py::str(modeV));
                const auto chosen = displayLayout::closestMode(offered, asked.width, asked.height, asked.rate);
                m.mode = chosen ? *chosen : QString();
            } catch (const LayoutError &e) {
                fail(QStringLiteral("%1: %2").arg(name, e.message));
            }
        }
        if (m.enabled && m.mode.isEmpty()) fail(QStringLiteral("%1 doesn't offer that resolution").arg(name));
        qint64 x = m.x, y = m.y;
        double scale = m.scale;
        QString why;
        const QString invalid = QStringLiteral("invalid position/scale for %1").arg(name);
        if (item.contains(QStringLiteral("x")) && !py::intFromValue(item["x"], &x, &why)) fail(invalid);
        if (item.contains(QStringLiteral("y")) && !py::intFromValue(item["y"], &y, &why)) fail(invalid);
        if (item.contains(QStringLiteral("scale")) && !py::floatFromValue(item["scale"], &scale, &why)) fail(invalid);
        if (std::llabs(x) > MAX_POSITION || std::llabs(y) > MAX_POSITION) fail(invalid);
        m.x = static_cast<int>(x);
        m.y = static_cast<int>(y);
        if (!(MIN_SCALE <= scale && scale <= MAX_SCALE)) fail(QStringLiteral("scale out of range for %1").arg(name));
        if (!m.mode.isEmpty()) {
            const auto p = displayLayout::parseMode(m.mode);
            QList<double> offered;
            for (const QJsonValue &v :
                 knownMon["scales"].toObject().value(QStringLiteral("%1x%2").arg(p.width).arg(p.height)).toArray())
                offered.append(v.toDouble());
            if (offered.isEmpty()) offered.append(1.0);
            // keep an unusual scale the user set elsewhere, as long as it gives whole pixels
            std::optional<double> clean;
            if (!offered.contains(scale) && scale == knownMon["scale"].toDouble(1.0))
                clean = displayLayout::cleanScale(p.width, p.height, scale);
            if (clean && *clean != 0) {
                m.scale = *clean;
            } else {
                double best = offered.first();
                for (double v : offered)
                    if (std::fabs(v - scale) < std::fabs(best - scale)) best = v;
                m.scale = best;
            }
        }
        const QJsonValue t = item.contains(QStringLiteral("transform")) ? item["transform"] : QJsonValue(m.transform);
        qint64 transform = 0;
        if (!py::wholeNumber(t, &transform) || transform < 0 || transform > 3)
            fail(QStringLiteral("invalid transform for %1").arg(name));
        m.transform = static_cast<int>(transform);
    }
    return layout;
}

struct How {
    int kind = 0; // 0 off, 1 copy, 2 shows
    QString copyOf;
    int w = 0, h = 0, transform = 0;
    double rate = 0, scale = 0;
    int x = 0, y = 0;
    bool operator==(const How &o) const {
        return kind == o.kind && copyOf == o.copyOf && w == o.w && h == o.h && transform == o.transform &&
               rate == o.rate && scale == o.scale && x == o.x && y == o.y;
    }
};

How howOf(const Item &m, bool positions) {
    How h;
    if (!m.enabled) return h;
    if (!m.mirrorOf.isEmpty()) {
        h.kind = 1;
        h.copyOf = m.mirrorOf;
        return h;
    }
    const auto p = displayLayout::parseMode(m.mode);
    h.kind = 2;
    h.w = p.width;
    h.h = p.height;
    h.rate = std::nearbyint(p.rate);
    h.scale = roundTo(m.scale, 2);
    h.transform = m.transform;
    if (positions) {
        h.x = m.x;
        h.y = m.y;
    }
    return h;
}

bool same(const Layout &a, const Layout &b, bool positions = true) {
    QHash<QString, How> ha, hb;
    for (const Item &m : a) ha.insert(m.name, howOf(m, positions));
    for (const Item &m : b) hb.insert(m.name, howOf(m, positions));
    return ha == hb;
}

// Tidy the layout, apply it, and return what was applied
Layout applyLayout(const Backend &backend, const Desktop &s, Layout layout, const Mons &monitors) {
    try {
        if (backend.traits.commonModes) {
            QList<QPair<QString, QStringList>> modes;
            for (const Mon &m : monitors) {
                QStringList list;
                for (const QJsonValue &x : m["available_modes"].toArray()) list.append(x.toString());
                modes.append({m["name"].toString(), list});
            }
            layout = displayLayout::withCommonModes(layout, modes);
        }
        layout = displayLayout::tidy(layout, isScaled(backend, monitors));
        backend.apply(s, layout);
    } catch (const LayoutError &e) {
        fail(e.message);
    } catch (const DisplayError &e) {
        fail(e.message);
    }
    return layout;
}

bool tookEffect(const Backend &backend, const Desktop &s, const Layout &layout) {
    const double deadline = now() + settleSeconds();
    while (true) {
        if (same(layoutOf(readMonitors(backend, s)), layout, false)) return true;
        if (now() > deadline) return false;
        QThread::msleep(200);
    }
}

bool isExtended(const Layout &layout) {
    if (layout.size() <= 1) return false;
    for (const Item &m : layout)
        if (!m.enabled || !m.mirrorOf.isEmpty()) return false;
    return true;
}

// Save the layout for this set of monitors, and the last extended one, for going back to "Extend"
void remember(const Layout &layout, const Mons &monitors, const Layout &before) {
    const QJsonObject current = saved();
    const QString key = setKey(monitors);
    // a JSON object keeps its keys sorted, not in the order they were saved: which old ones go is by name, but never
    // the new one
    const auto withThis = [&](const QString &name, const QJsonValue &value) {
        QJsonObject kept = current[name].toObject();
        if (!value.isNull()) kept.remove(key);
        const QStringList keys = kept.keys();
        const int room = value.isNull() ? MAX_SAVED : MAX_SAVED - 1;
        for (int i = 0; i < keys.size() - room; ++i) kept.remove(keys[i]);
        if (!value.isNull()) kept[key] = value;
        return kept;
    };
    QJsonValue extended = QJsonValue::Null;
    if (isExtended(layout))
        extended = layoutJson(layout);
    else if (isExtended(before))
        extended = layoutJson(before);
    QJsonValue main = QJsonValue::Null;
    for (const Item &m : layout)
        if (m.primary) {
            main = m.name;
            break;
        }
    config::update({{"displays", QJsonObject{{"main", main},
                                             {"layouts", withThis(QStringLiteral("layouts"), layoutJson(layout))},
                                             {"extended", withThis(QStringLiteral("extended"), extended)}}}});
}

void forgetPending() {
    if (!g_pending) return;
    if (g_pending->timer) {
        g_pending->timer->stop();
        g_pending->timer->deleteLater();
    }
    g_pending.reset();
}

QJsonObject revertNow();

void timeIsUp() {
    try {
        if (g_pending && g_pending->deadline <= now() + 0.5) revertNow();
    } catch (const Failure &e) {
        std::fprintf(stderr, "displays: couldn't undo the change (%s)\n", qPrintable(e.message));
    } catch (const LayoutError &e) {
        std::fprintf(stderr, "displays: couldn't undo the change (%s)\n", qPrintable(e.message));
    }
}

// Apply make(monitors) -> layout. With `confirm`, it's undone again unless keep() is called in time.
template <typename Make> QJsonObject change(Make make, bool confirm) {
    const Found f = found();
    const Mons monitors = readMonitors(*f.backend, f.desktop);
    if (monitors.isEmpty())
        fail(QStringLiteral("%1 didn't say which displays are connected").arg(f.backend->traits.label));
    const Layout before = layoutOf(monitors);
    Layout layout;
    try {
        layout = make(monitors);
    } catch (const LayoutError &e) {
        fail(e.message);
    }
    const Layout undo =
        g_pending ? g_pending->undo : before; // a second change within the 15 s: back to the last kept one
    forgetPending();
    Layout applied;
    try {
        applied = applyLayout(*f.backend, f.desktop, layout, monitors);
    } catch (const Failure &) {
        if (!same(layoutOf(readMonitors(*f.backend, f.desktop)), before))
            applyLayout(*f.backend, f.desktop, before, monitors); // refused halfway through
        throw;
    }
    if (!tookEffect(*f.backend, f.desktop, applied)) {
        applyLayout(*f.backend, f.desktop, before, monitors);
        fail(QStringLiteral("%1 didn't switch to that, so the previous setup was put back")
                 .arg(f.backend->traits.label));
    }
    if (confirm && !f.backend->traits.confirms) {
        auto *timer = new QTimer(QCoreApplication::instance());
        timer->setSingleShot(true);
        QObject::connect(timer, &QTimer::timeout, timeIsUp);
        g_pending = Pending{undo, applied, now() + confirmSeconds(), timer};
        timer->start(static_cast<int>(confirmSeconds() * 1000));
    } else {
        remember(applied, monitors, before);
    }
    return describe();
}

QJsonObject revertNow() {
    if (g_pending) {
        const Pending was = *g_pending;
        forgetPending();
        const Found f = found();
        const Mons monitors = readMonitors(*f.backend, f.desktop);
        QSet<QString> connected, wanted;
        for (const Mon &m : monitors) connected.insert(m["name"].toString());
        for (const Item &m : was.undo) wanted.insert(m.name);
        if (wanted == connected) {
            applyLayout(*f.backend, f.desktop, was.undo, monitors);
            tookEffect(*f.backend, f.desktop, was.undo);
        }
    }
    return describe();
}

// Displays that show nothing of their own have no place worth keeping: tidy() puts them to the right of the main one
Layout besideMain(const Layout &layout) {
    const Item *main = &layout.first();
    for (const Item &m : layout)
        if (m.primary) {
            main = &m;
            break;
        }
    Layout out;
    for (Item m : layout) {
        if (!(m.enabled && m.mirrorOf.isEmpty())) {
            m.x = main->x;
            m.y = main->y;
        }
        out.append(m);
    }
    return out;
}

// Runs what throws LayoutError for the callers that don't expect it : here it is a refusal
template <typename F> auto guarded(F f) -> decltype(f()) {
    try {
        return f();
    } catch (const LayoutError &e) {
        fail(e.message);
    }
}

// Which connectors have a monitor, and which desktops are running. Cheap: a few small files, no programs.
QStringList connected() {
    QStringList plugged;
    for (const QString &rel : sysfs::glob(QStringLiteral("sys/class/drm/card*-*/status"))) {
        QFile f(sysfs::abs(rel));
        if (f.open(QIODevice::ReadOnly) && QString::fromUtf8(f.readAll()).trimmed() == QLatin1String("connected"))
            plugged.append(rel);
    }
    QStringList desktops;
    for (const auto &s : session::sessions()) {
        QStringList hypr = QDir(s.second + QStringLiteral("/hypr"))
                               .entryList(QDir::AllEntries | QDir::System | QDir::NoDotAndDotDot, QDir::Name);
        for (const QString &n : hypr) desktops.append(s.second + QStringLiteral("/hypr/") + n);
        QStringList sway = QDir(s.second).entryList({QStringLiteral("sway-ipc.*.sock")},
                                                    QDir::AllEntries | QDir::System | QDir::NoDotAndDotDot, QDir::Name);
        for (const QString &n : sway) desktops.append(s.second + QLatin1Char('/') + n);
    }
    QStringList x11 =
        QDir(QStringLiteral("/tmp/.X11-unix"))
            .entryList({QStringLiteral("X*")}, QDir::AllEntries | QDir::System | QDir::NoDotAndDotDot, QDir::Name);
    for (const QString &n : x11) desktops.append(QStringLiteral("/tmp/.X11-unix/") + n);
    return QStringList{plugged.join(QLatin1Char('\n')), QStringLiteral("--"), desktops.join(QLatin1Char('\n'))};
}

} // namespace

QJsonObject describe() {
    const auto f = displays::find();
    if (!f) return {{"available", false}, {"monitors", QJsonArray()}};
    const Mons monitors = readMonitors(*f->backend, f->desktop);
    QJsonArray list;
    for (const Mon &m : monitors) list.append(m);
    QJsonValue confirm = QJsonValue::Null;
    if (g_pending) confirm = static_cast<qint64>(std::max(0.0, std::nearbyint(g_pending->deadline - now())));
    return {{"available", true},
            {"desktop", f->backend->traits.label},
            {"scaled", isScaled(*f->backend, monitors)},
            {"monitors", list},
            {"confirm_seconds", confirm}};
}

QJsonObject arrange(const QJsonValue &layout, bool confirm) {
    return guarded([&] { return change([&](const Mons &monitors) { return checked(layout, monitors); }, confirm); });
}

QJsonObject project(const QString &mode, const QJsonValue &name, bool confirm) {
    return guarded([&] {
        return change(
            [&](const Mons &monitors) -> Layout {
                std::optional<QString> target;
                if (!(name.isUndefined() || name.isNull())) target = py::str(name);
                if (mode == QLatin1String("extend") && !isExtended(layoutOf(monitors))) {
                    const QJsonValue before = saved()["extended"].toObject().value(setKey(monitors));
                    try {
                        if (py::truthy(before))
                            return checked(before,
                                           monitors); // where the screens were before duplicating or switching one off
                    } catch (const Failure &) {
                        // from another version, or a mode the monitor no longer has
                    }
                    return displayLayout::project(besideMain(layoutOf(monitors)), mode);
                }
                if (name.isString() &&
                    (name.toString() == QLatin1String("internal") || name.toString() == QLatin1String("external"))) {
                    const bool wantInternal = name.toString() == QLatin1String("internal");
                    target.reset();
                    for (const Mon &m : monitors)
                        if (m["internal"].toBool() == wantInternal) {
                            target = m["name"].toString();
                            break;
                        }
                    if (!target)
                        fail(wantInternal ? QStringLiteral("there is no laptop screen")
                                          : QStringLiteral("no external display is connected"));
                }
                return displayLayout::project(layoutOf(monitors), mode, target);
            },
            confirm);
    });
}

QJsonObject keep() {
    return guarded([&] {
        if (g_pending) {
            const Pending was = *g_pending;
            forgetPending();
            const Found f = found();
            remember(was.applied, readMonitors(*f.backend, f.desktop), was.undo);
        }
        return describe();
    });
}

QJsonObject revert() {
    return guarded([&] { return revertNow(); });
}

// ---- plugging in and out
bool restore(bool rescueOnly) {
    return guarded([&] {
        const auto f = displays::find();
        if (!f || f->backend->traits.remembers || g_pending) return false;
        const Mons monitors = readMonitors(*f->backend, f->desktop);
        if (monitors.isEmpty()) return false;
        const Layout current = layoutOf(monitors);
        bool dark = true;
        for (const Item &m : current) dark = dark && !(m.enabled && m.mirrorOf.isEmpty());
        const QJsonValue savedLayout = saved()["layouts"].toObject().value(setKey(monitors));
        if (py::truthy(savedLayout) && !(rescueOnly && !dark)) {
            std::optional<Layout> layout;
            try {
                layout = displayLayout::tidy(checked(savedLayout, monitors), isScaled(*f->backend, monitors));
            } catch (const Failure &) {
            } catch (const LayoutError &) { // saved by another version, or the monitor's modes changed
            }
            if (layout && !same(*layout, current)) {
                applyLayout(*f->backend, f->desktop, *layout, monitors);
                return true;
            }
            if (layout) return false;
        }
        if (dark) {
            applyLayout(*f->backend, f->desktop, displayLayout::project(besideMain(current), QStringLiteral("extend")),
                        monitors);
            return true;
        }
        return false;
    });
}

void startWatcher(double everySeconds) {
    struct State {
        std::optional<QStringList> done, seen;
    };
    static State state; // lives as long as the program: a watcher is never stopped
    auto *timer = new QTimer(QCoreApplication::instance());
    timer->setInterval(std::max(50, static_cast<int>(everySeconds * 1000)));
    QObject::connect(timer, &QTimer::timeout, [] {
        try {
            const QStringList nowSeen = connected();
            if (!(state.done && *state.done == nowSeen) && state.seen &&
                *state.seen == nowSeen) { // the same twice: a monitor that's being plugged in has settled
                const bool firstLook = !state.done.has_value();
                state.done = nowSeen; // set first: a restore that fails is not tried again until something changes
                restore(firstLook);   // when only the service started, leave a working setup alone
            }
            state.seen = nowSeen;
        } catch (const Failure &e) { // a watcher must survive whatever a half-started desktop answers
            std::fprintf(stderr, "displays: %s\n", qPrintable(e.message));
            state.done = state.seen;
        } catch (...) {
            state.done = state.seen;
        }
    });
    timer->start();
}

} // namespace monitors
