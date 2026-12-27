#include "hardware/keyboard.h"

#include "base/config.h"
#include "base/failure.h"
#include "base/jsonutil.h"
#include "base/pyformat.h"
#include "hardware/sysfs.h"

#include <QJsonArray>

#include <algorithm>

namespace keyboard {

namespace {

std::optional<QString> rgbFile() {
    const auto d = sysfs::kbdBacklightDir();
    if (d && sysfs::exists(*d + QStringLiteral("/kbd_rgb_mode"))) return *d + QStringLiteral("/kbd_rgb_mode");
    return std::nullopt;
}

const QStringList MODES{"static", "breathing", "color_cycle", "strobe"}; // the position is the number the driver wants

void check(const QString &mode, const QJsonArray &rgb, const QJsonValue &speed) {
    if (!MODES.contains(mode)) {
        QStringList sorted = MODES;
        sorted.sort();
        throw HardwareError{QStringLiteral("mode must be one of ") + py::repr(sorted)};
    }
    const auto inRange = [](const QJsonValue &v, qint64 max) {
        qint64 n = 0;
        return py::wholeNumber(v, &n) && n >= 0 && n <= max;
    };
    if (rgb.size() != 3 || !std::all_of(rgb.begin(), rgb.end(), [&](const QJsonValue &v) { return inRange(v, 255); }))
        throw HardwareError{QStringLiteral("rgb must be three integers 0-255")};
    if (!inRange(speed, 2)) throw HardwareError{QStringLiteral("speed must be 0, 1 or 2")};
}

} // namespace

bool available() { return rgbFile().has_value(); }

QJsonObject state() {
    QJsonObject saved = config::get().value(QStringLiteral("keyboard_rgb")).toObject();
    if (saved.isEmpty()) saved = {{"mode", "static"}, {"rgb", QJsonArray{255, 255, 255}}, {"speed", 0}};
    return json::merged({{"available", available()}}, saved);
}

void set(const QString &mode, const QJsonArray &rgb, const QJsonValue &speed) {
    if (!available()) throw HardwareError{QStringLiteral("keyboard RGB isn't exposed by this kernel")};
    check(mode, rgb, speed);
    const auto whole = [](const QJsonValue &v) { return static_cast<qint64>(v.toDouble()); };
    const QString err = sysfs::write(*rgbFile(), QStringLiteral("1 %1 %2 %3 %4 %5")
                                                     .arg(MODES.indexOf(mode))
                                                     .arg(whole(rgb[0]))
                                                     .arg(whole(rgb[1]))
                                                     .arg(whole(rgb[2]))
                                                     .arg(whole(speed)));
    if (!err.isEmpty()) throw HardwareError{QStringLiteral("kbd_rgb_mode: write failed (%1)").arg(err)};
    config::update({{"keyboard_rgb", QJsonObject{{"mode", mode}, {"rgb", rgb}, {"speed", whole(speed)}}}});
}

// A saved keyboard state (from a backup), or HardwareError
QJsonObject checkSaved(const QJsonValue &saved) {
    const QJsonObject o = saved.toObject();
    if (!o["rgb"].isArray()) throw HardwareError{QStringLiteral("keyboard lighting is malformed")};
    const QJsonValue speed = o.contains(QStringLiteral("speed")) ? o["speed"] : QJsonValue(0);
    check(o["mode"].toString(), o["rgb"].toArray(), speed);
    return {{"mode", o["mode"]}, {"rgb", o["rgb"]}, {"speed", speed}};
}

// Re-apply the last saved colours (boot, resume): the hardware can't be read back, and the firmware may not keep them.
QJsonObject enforce() {
    if (!available()) return {};
    const QJsonObject saved = config::get().value(QStringLiteral("keyboard_rgb")).toObject();
    if (saved.isEmpty()) return {};
    try {
        if (!saved.contains(QStringLiteral("mode")) || !saved.contains(QStringLiteral("rgb")) ||
            !saved.contains(QStringLiteral("speed")))
            return {{"keyboard_rgb", QStringLiteral("error: 'mode'")}};
        set(saved["mode"].toString(), saved["rgb"].toArray(), saved["speed"]);
        config::update({{"keyboard_rgb", saved}}); // set() saves what it was given: put back exactly what was there
        return {{"keyboard_rgb", QStringLiteral("ok")}};
    } catch (const HardwareError &e) {
        return {{"keyboard_rgb", QStringLiteral("error: ") + e.message}};
    }
}

} // namespace keyboard
