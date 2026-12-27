#pragma once
// The arithmetic of a monitor arrangement: sizes, clean scales, and no holes between screens (a port of backend/coolpilot/desktop/display_layout.py).
// Pure: no files, no programs. Positions are in *scaled* pixels, as every Wayland desktop counts them: a 1920-pixel-wide screen at 125% is 1536 wide.
// Everything that Python kept in a dict in insertion order is a list here, in the same order: `settle` and `tidy` depend on it.
#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>

#include <array>
#include <optional>

namespace displayLayout {

// Python's LayoutError: its words reach the page unchanged
struct LayoutError {
    QString message;
};

struct Mode {
    int width = 0, height = 0;
    double rate = 0;
};

// One monitor of a layout. An empty `mode` is a monitor with none (Python's None); an empty `mirrorOf` is None.
struct Item {
    QString name;
    bool enabled = true;
    int x = 0, y = 0;
    QString mode;
    double scale = 1.0;
    int transform = 0;
    bool primary = false;
    QString mirrorOf;
};
using Layout = QList<Item>;
using Box = std::array<int, 4>;   // x, y, width, height
using Boxes = QList<QPair<QString, Box>>;

bool isInternal(const QString &name);
Mode parseMode(const QString &mode);                                     // throws LayoutError
// The offered mode with this size and the nearest refresh rate (rates are rounded differently everywhere); the first of equals by the mode text
std::optional<QString> closestMode(const QStringList &modes, int width, int height, std::optional<double> rate);   // throws LayoutError
// The nearest scale that divides the screen into whole pixels, in Wayland's steps of 1/120, within 0.13 of the wanted one
std::optional<double> cleanScale(int width, int height, double wanted);
QList<double> scales(int width, int height);                             // what Windows offers, moved to the clean ones
QPair<int, int> logicalSize(const Item &item, bool scaled = true);       // throws LayoutError
// Move screens as little as possible until all of them touch and none overlap, like Windows does. `anchor` stays where it is; the result starts at 0,0.
Boxes settle(const Boxes &boxes, const QString &anchor);
// The layout as it will really be applied: exactly one main display, positions without holes or overlaps
Layout tidy(const Layout &layout, bool scaled = true);                   // throws LayoutError
// Windows' "Multiple displays" list (Win+P): extend, duplicate, or only one display (`name`)
Layout project(const Layout &layout, const QString &mode, const std::optional<QString> &name = std::nullopt);   // throws LayoutError
// For desktops that can only duplicate at one shared resolution: the largest that all copies have. `modes` is the list each display offers.
Layout withCommonModes(const Layout &layout, const QList<QPair<QString, QStringList>> &modes);                  // throws LayoutError

}  // namespace displayLayout
