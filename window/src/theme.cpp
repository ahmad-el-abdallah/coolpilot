// Theme watching follows Omacut (MIT, David Heinemeier Hansson).
#include "theme.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>

#include <cmath>

namespace {

// Without Omarchy: Vibe's own palettes.
const QHash<QString, QColor> &fallbackColors(bool light) {
    static const QHash<QString, QColor> dark{
        {"accent", QColor("#82fb9c")},
        {"background", QColor("#0b0c16")},
        {"foreground", QColor("#ddf7ff")},
        {"dark_background", QColor("#080910")},
        {"lighter_background", QColor("#151828")},
        {"selection", QColor("#1f253a")},
        {"muted", QColor("#2d3450")},
        {"dark_foreground", QColor("#6a6e95")},
        {"light_foreground", QColor("#b5c5db")},
        {"red", QColor("#ff8b8b")},
        {"yellow", QColor("#f0c56a")},
        {"green", QColor("#82fb9c")},
    };
    static const QHash<QString, QColor> paper{
        {"accent", QColor("#157f3c")},
        {"background", QColor("#fbfcfd")},
        {"foreground", QColor("#141826")},
        {"dark_background", QColor("#f1f3f7")},
        {"lighter_background", QColor("#eceff5")},
        {"selection", QColor("#e3e7f0")},
        {"muted", QColor("#c5cbd9")},
        {"dark_foreground", QColor("#6b7289")},
        {"light_foreground", QColor("#3a4157")},
        {"red", QColor("#c0352b")},
        {"yellow", QColor("#8a5a00")},
        {"green", QColor("#157f3c")},
    };
    return light ? paper : dark;
}

QColor mix(const QColor &a, const QColor &b, double amount) {
    return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * amount, a.greenF() + (b.greenF() - a.greenF()) * amount,
                            a.blueF() + (b.blueF() - a.blueF()) * amount);
}

// Older and hand-made themes name some colors differently. Each key takes the
// first of its other names the theme has, in the order omarchy-theme-color
// (Omarchy's full resolver) tries them.
const QList<QStringList> &aliases() {
    static const QList<QStringList> aliases{
        {"background", "bg", "color0"},
        {"foreground", "fg", "color7"},
        {"red", "color1"},
        {"green", "color2"},
        {"yellow", "color3"},
        {"muted", "color8", "dark_foreground"},
        {"selection", "selection_background", "color8", "background"},
    };
    return aliases;
}

double luminance(const QColor &c) {
    auto linear = [](double v) { return v <= .04045 ? v / 12.92 : std::pow((v + .055) / 1.055, 2.4); };
    return .2126 * linear(c.redF()) + .7152 * linear(c.greenF()) + .0722 * linear(c.blueF());
}

// Moves a colour towards the text colour until it can be read.
QColor readable(QColor colour, const QColor &on, const QColor &towards, double wanted) {
    for (int i = 0; i < 20 && Theme::contrast(colour, on) < wanted; ++i) colour = mix(colour, towards, .12);
    return colour;
}

bool hueWithin(const QColor &colour, int from, int to) {
    const int hue = colour.hsvHue();
    if (hue < 0 || colour.hsvSaturationF() < .2) return false;
    return from <= to ? hue >= from && hue <= to : hue >= from || hue <= to;
}

const QString portalService = "org.freedesktop.portal.Desktop", portalPath = "/org/freedesktop/portal/desktop",
              portalSettings = "org.freedesktop.portal.Settings", appearance = "org.freedesktop.appearance",
              interfaceSettings = "org.gnome.desktop.interface";

} // namespace

double Theme::contrast(const QColor &a, const QColor &b) {
    const double x = luminance(a) + .05, y = luminance(b) + .05;
    return x > y ? x / y : y / x;
}

Theme::Theme() : m_directory(QDir::homePath() + "/.local/state/omarchy/current") {
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(80);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] { m_debounce.start(); });
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, [this] { m_debounce.start(); });
    connect(&m_debounce, &QTimer::timeout, this, &Theme::reload);

    reload();
    derive();
    askPortal();
}

void Theme::setLight(bool light) {
    if (light == m_desktopLight) return;
    m_desktopLight = light;
    if (m_colors.isEmpty()) {
        m_light = light;
        derive();
        emit changed();
    }
}

// The desktop's light or dark setting, from the same place on every desktop.
void Theme::askPortal() {
    auto bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) return;
    bus.connect(portalService, portalPath, portalSettings, "SettingChanged", this,
                SLOT(portalChanged(QString, QString, QDBusVariant)));
    for (const auto &[space, key] :
         {std::pair<QString, QString>(appearance, "color-scheme"), {interfaceSettings, "enable-animations"}}) {
        QDBusMessage read = QDBusMessage::createMethodCall(portalService, portalPath, portalSettings, "Read");
        read << space << key;
        auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(read, 3000), this);
        connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, space = space, key = key] {
            watcher->deleteLater();
            const QDBusPendingReply<QDBusVariant> reply = *watcher;
            if (!reply.isError()) portalChanged(space, key, reply.value());
        });
    }
}

void Theme::portalChanged(const QString &space, const QString &key, const QDBusVariant &value) {
    const bool scheme = space == appearance && key == "color-scheme",
               animations = space == interfaceSettings && key == "enable-animations";
    if (!scheme && !animations) return;
    // Read wraps the value in a variant once more than the signal does.
    QVariant v = value.variant();
    while (v.userType() == qMetaTypeId<QDBusVariant>()) v = v.value<QDBusVariant>().variant();
    if (animations) {
        if (m_reducedMotion == v.toBool()) {
            m_reducedMotion = !v.toBool();
            emit changed();
        }
        return;
    }
    setLight(v.toUInt() == 2); // 1 prefers dark, 2 light, 0 says nothing
}

void Theme::derive() {
    const QColor bg = background(), fg = foreground();
    // A theme's own shade, or one mixed from its background and text.
    auto own = [&](const char *key, const QColor &otherwise) {
        return m_colors.isEmpty() || m_colors.contains(key) ? color(key) : otherwise;
    };
    Roles r;
    r.side = own("dark_background", mix(bg, QColor(Qt::black), m_light ? .035 : .25));
    r.field = own("lighter_background", mix(bg, fg, .055));
    r.panel = m_light ? mix(bg, QColor(Qt::white), .6) : mix(bg, r.field, .55);
    r.button = own("selection", mix(bg, fg, .11));
    // A theme's selection can be its accent, or the background itself.
    if (contrast(r.button, bg) < 1.12 || contrast(r.button, bg) > 3) r.button = mix(bg, fg, .11);
    r.buttonHover = mix(r.button, fg, .07);
    r.line = mix(bg, fg, .06);
    r.outline = own("muted", mix(bg, fg, .2));
    if (contrast(r.outline, bg) < 1.25 || contrast(r.outline, bg) > 4) r.outline = mix(bg, fg, .2);
    r.body = readable(own("light_foreground", mix(fg, bg, .2)), r.button, fg, 6);
    const QColor grey = own("dark_foreground", mix(fg, bg, .5));
    r.dim = readable(mix(grey, r.body, .45), bg, fg, 4.6);
    // Yellow means look here and red means broken, so a theme whose "red" is
    // a green gets Vibe's own instead.
    const QHash<QString, QColor> &plain = fallbackColors(m_light);
    const QColor yellow = color("yellow"), red = color("red"), green = color("green");
    r.warning = readable(hueWithin(yellow, 25, 62) ? yellow : plain["yellow"], bg, fg, 4.5);
    r.bad = readable(hueWithin(red, 335, 18) ? red : plain["red"], bg, fg, 4.5);
    r.good = hueWithin(accent(), 85, 170) ? accent()
                                          : readable(hueWithin(green, 70, 170) ? green : plain["green"], bg, fg, 3.5);
    m_role = r;
}

// Every `key = "#rrggbb"` in a colors.toml, quoted or bare, with or without a
// trailing comment, and whether the theme is light: its `mode`, a light.mode
// file beside it, or failing both a light background, as Omarchy decides it.
Theme::Palette Theme::readThemeColors(const QString &path) {
    Palette palette;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return palette;
    static const QRegularExpression entry(
        R"re(^\s*([a-z0-9_]+)\s*=\s*(["']?)(#[0-9a-fA-F]{6}|light|dark)\2\s*(#.*)?$)re");
    QHash<QString, QString> modes;
    while (!file.atEnd()) {
        const auto match = entry.match(QString::fromUtf8(file.readLine()).trimmed());
        if (!match.hasMatch()) continue;
        const QString key = match.captured(1), value = match.captured(3);
        if (value.startsWith('#'))
            palette.colors.insert(key, QColor(value));
        else
            modes.insert(key, value);
    }
    for (const QStringList &names : aliases())
        for (const QString &name : names.mid(1))
            if (!palette.colors.contains(names.first()) && palette.colors.contains(name))
                palette.colors.insert(names.first(), palette.colors.value(name));

    QString mode = modes.value("mode", modes.value("theme_type"));
    if (mode.isEmpty() && QFileInfo::exists(QFileInfo(path).absolutePath() + "/light.mode")) mode = "light";
    if (mode.isEmpty() && palette.colors.contains("background")) {
        const QColor background = palette.colors.value("background");
        mode = background.red() + background.green() + background.blue() > 382 ? "light" : "dark";
    }
    palette.light = mode == "light";
    return palette;
}

QColor Theme::color(const QString &key) const {
    if (const auto it = m_colors.constFind(key); it != m_colors.constEnd()) return *it;
    const auto &fallback = fallbackColors(m_light);
    return fallback.value(key, fallback.value("foreground"));
}

// Black or white, whichever reads on the accent (WCAG relative luminance).
QColor Theme::accentForeground() const { return luminance(accent()) > .179 ? QColor("black") : QColor("white"); }

void Theme::reload() {
    const auto paths = m_watcher.files() + m_watcher.directories();
    if (!paths.isEmpty()) m_watcher.removePaths(paths);

    // A theme switch replaces symlinks and files, so watch the parents too and
    // re-arm after every change. Watching the nearest existing ancestor means
    // installing Omarchy later works without restarting the app.
    QString ancestor = m_directory;
    while (!QFileInfo::exists(ancestor) && ancestor != "/") ancestor = QFileInfo(ancestor).absolutePath();
    QStringList candidates{ancestor, QFileInfo(ancestor).absolutePath(), m_directory, m_directory + "/theme",
                           m_directory + "/theme/colors.toml"};
    candidates.removeDuplicates();
    for (const auto &path : candidates)
        if (QFileInfo::exists(path)) m_watcher.addPath(path);

    const Palette palette = readThemeColors(m_directory + "/theme/colors.toml");
    const bool light = palette.colors.isEmpty() ? m_desktopLight : palette.light;
    if (palette.colors != m_colors || light != m_light) {
        m_colors = palette.colors;
        m_light = light;
        derive();
        emit changed();
    }
}
