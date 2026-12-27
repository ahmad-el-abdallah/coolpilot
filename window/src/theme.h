#pragma once

#include <QColor>
#include <QDBusVariant>
#include <QFileSystemWatcher>
#include <QHash>
#include <QLocalSocket>
#include <QObject>
#include <QProcess>
#include <QTimer>
#include <QVariantMap>

// Follows the Omarchy theme live: its whole palette, whether it is light or
// dark, and Hyprland's window rounding as radius. Without an Omarchy theme it
// uses Vibe's own palette and follows the desktop's light or dark setting.
class Theme : public QObject {
    Q_OBJECT
    Q_PROPERTY(QColor accent READ accent NOTIFY changed)
    Q_PROPERTY(QColor accentForeground READ accentForeground NOTIFY changed)
    Q_PROPERTY(QColor background READ background NOTIFY changed)
    Q_PROPERTY(QColor foreground READ foreground NOTIFY changed)
    Q_PROPERTY(QVariantMap colors READ colors NOTIFY changed)
    Q_PROPERTY(bool light READ light NOTIFY changed)
    Q_PROPERTY(int radius READ radius NOTIFY changed)
    // Corners are a size times this: 1 as designed, 0 for sharp ones.
    Q_PROPERTY(qreal round READ round NOTIFY changed)
    // The colours the window is drawn with, by what they are for.
    Q_PROPERTY(QColor side READ side NOTIFY changed)
    Q_PROPERTY(QColor panel READ panel NOTIFY changed)
    Q_PROPERTY(QColor field READ field NOTIFY changed)
    Q_PROPERTY(QColor button READ button NOTIFY changed)
    Q_PROPERTY(QColor buttonHover READ buttonHover NOTIFY changed)
    Q_PROPERTY(QColor code READ code NOTIFY changed)
    Q_PROPERTY(QColor line READ line NOTIFY changed)
    Q_PROPERTY(QColor outline READ outline NOTIFY changed)
    Q_PROPERTY(QColor body READ body NOTIFY changed)
    Q_PROPERTY(QColor dim READ dim NOTIFY changed)
    Q_PROPERTY(QColor faint READ faint NOTIFY changed)
    Q_PROPERTY(QColor good READ good NOTIFY changed)
    Q_PROPERTY(QColor warning READ warning NOTIFY changed)
    Q_PROPERTY(QColor bad READ bad NOTIFY changed)
    Q_PROPERTY(bool reducedMotion READ reducedMotion NOTIFY changed)

public:
    // Tests pass a temp directory, a fake hyprctl, and their own event socket.
    explicit Theme(const QString &currentDirectory = {}, QObject *parent = nullptr, const QString &hyprctl = {},
                   const QString &hyprlandEvents = {});
    ~Theme() override;

    QColor accent() const { return color("accent"); }
    QColor accentForeground() const;
    QColor background() const { return color("background"); }
    QColor foreground() const { return color("foreground"); }
    QVariantMap colors() const;
    bool light() const { return m_light; }
    int radius() const { return m_radius; }
    qreal round() const { return m_matchWindows ? qBound(0.0, m_radius / 10.0, 1.6) : 1.0; }
    void setMatchWindows(bool match);
    // Vibe's own palette, light or dark, when there is no Omarchy theme.
    void setLight(bool light);
    bool reducedMotion() const { return m_reducedMotion; }
    bool omarchy() const { return !m_colors.isEmpty(); }

    QColor side() const { return m_role.side; }
    QColor panel() const { return m_role.panel; }
    QColor field() const { return m_role.field; }
    QColor button() const { return m_role.button; }
    QColor buttonHover() const { return m_role.buttonHover; }
    QColor code() const { return m_role.code; }
    QColor line() const { return m_role.line; }
    QColor outline() const { return m_role.outline; }
    QColor body() const { return m_role.body; }
    QColor dim() const { return m_role.dim; }
    QColor faint() const { return m_role.faint; }
    QColor good() const { return m_role.good; }
    QColor warning() const { return m_role.warning; }
    QColor bad() const { return m_role.bad; }

    // The flat plate behind a project's picture: its main colour, quiet enough
    // for the picture to stand out on it.
    Q_INVOKABLE QColor plate(const QColor &tint) const;
    static double contrast(const QColor &a, const QColor &b);

    struct Palette {
        QHash<QString, QColor> colors;
        bool light = false;
    };
    static Palette readThemeColors(const QString &path);

signals:
    void changed();

private slots:
    void portalChanged(const QString &space, const QString &key, const QDBusVariant &value);

private:
    QColor color(const QString &key) const;
    void reload();
    void refreshRounding();
    void derive();
    void askPortal();
    struct Roles {
        QColor side, panel, field, button, buttonHover, code, line, outline, body, dim, faint, good, warning, bad;
    } m_role;
    bool m_desktopLight = false;
    bool m_matchWindows = false, m_reducedMotion = false;

    QString m_directory;
    QHash<QString, QColor> m_colors;
    bool m_light = false;
    QFileSystemWatcher m_watcher;
    QTimer m_debounce;
    QString m_hyprctl;
    int m_radius = 0;
    bool m_roundingAgain = false;
    QProcess m_roundingProcess;
    QTimer m_roundingTimeout;
    QLocalSocket m_events;
    QTimer m_reconnect;
};
