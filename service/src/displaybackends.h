#pragma once
// One backend per kind of desktop, all with the same two things: read() says what is connected and how it is set, apply() makes a layout so
// (and, where the desktop doesn't do it itself, saves it for the next login). A port of backend/coolpilot/desktop/display_backends/.
#include "displaylayout.h"
#include "session.h"

#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>
#include <optional>

namespace displays {

// A refusal in the backend's own words (Python's DisplayError)
struct DisplayError {
    QString message;
};

// What a desktop does by itself
struct Traits {
    QString label;
    bool scaled = true;         // positions count scaled pixels (X11 counts real ones)
    bool remembers = false;     // restores each set of monitors by itself when one is plugged in or out
    bool confirms = false;      // shows its own "keep these changes?" question
    bool commonModes = false;   // duplicates only between displays that run at the same resolution
};

// The logged-in user's desktop: whose it is, where its sockets are, and what its programs need in their environment ("NAME=value")
struct Desktop {
    uint uid = 0;
    QString rundir;
    QStringList env;
};

// One monitor as a backend reports it: name, description, make, model, width, height, refresh_rate, x, y, scale, transform, focused, disabled,
// mirror_of (a name or null), available_modes (a list of "WxH@R" texts) - and optionally "scaled", "scales", "primary" when the desktop knows.
using Monitor = QJsonObject;

struct Backend {
    Traits traits;
    QList<Monitor> (*read)(const Desktop &);
    void (*apply)(const Desktop &, const displayLayout::Layout &);   // throws DisplayError
};

extern const Backend hyprland, sway, kde, x11, gnome;

// Programs in the user's session (a DesktopSession's run / output): none when it can't be started or takes longer than the timeout
std::optional<session::Run> run(const Desktop &s, const QStringList &cmd, int timeoutMs = 10000);
// What the program printed, or none if it failed
std::optional<QString> output(const Desktop &s, const QStringList &cmd);
// Starts a program that is left running by itself (a daemon, a mirror window)
void start(const Desktop &s, const QStringList &cmd);
bool onPath(const QString &program);
// round(scale, 6) as Python writes it, and "%.2f"
QString scaleText(double scale);
QString fixed2(double v);

struct Found {
    const Backend *backend;
    Desktop desktop;
};
// The backend for whoever is logged in, or none when there is no desktop we can talk to
std::optional<Found> find();

}  // namespace displays
