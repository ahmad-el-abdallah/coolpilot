#include "hardware.h"

#include "config.h"
#include "pyformat.h"
#include "sysfs.h"

#include <QJsonArray>

namespace keyboard {

static std::optional<QString> rgbFile() {
    const auto d = sysfs::kbdBacklightDir();
    if (d && sysfs::exists(*d + QStringLiteral("/kbd_rgb_mode"))) return *d + QStringLiteral("/kbd_rgb_mode");
    return std::nullopt;
}

bool available() { return rgbFile().has_value(); }

QJsonObject state() {
    QJsonObject saved = config::get().value(QStringLiteral("keyboard_rgb")).toObject();
    if (saved.isEmpty()) saved = {{"mode", "static"}, {"rgb", QJsonArray{255, 255, 255}}, {"speed", 0}};
    QJsonObject out{{"available", available()}};
    for (auto it = saved.begin(); it != saved.end(); ++it) out.insert(it.key(), it.value());
    return out;
}

void set(const QString &mode, const QJsonArray &rgb, const QJsonValue &speedValue) {
    if (!available()) throw HardwareError{QStringLiteral("keyboard RGB isn't exposed by this kernel")};
    static const QStringList modes{"static", "breathing", "color_cycle", "strobe"};
    if (!modes.contains(mode)) {
        QStringList sorted = modes;
        sorted.sort();
        throw HardwareError{QStringLiteral("mode must be one of ") + py::repr(sorted)};
    }
    qint64 c[3] = {0, 0, 0};
    bool good = rgb.size() == 3;
    for (int i = 0; good && i < 3; ++i) good = py::wholeNumber(rgb[i], &c[i]) && c[i] >= 0 && c[i] <= 255;
    if (!good) throw HardwareError{QStringLiteral("rgb must be three integers 0-255")};
    qint64 speed = 0;
    if (!py::wholeNumber(speedValue, &speed) || speed < 0 || speed > 2) throw HardwareError{QStringLiteral("speed must be 0, 1 or 2")};
    const QString err = sysfs::write(*rgbFile(), QStringLiteral("1 %1 %2 %3 %4 %5").arg(modes.indexOf(mode)).arg(c[0]).arg(c[1]).arg(c[2]).arg(speed));
    if (!err.isEmpty()) throw HardwareError{QStringLiteral("kbd_rgb_mode: write failed (%1)").arg(err)};
    config::update({{"keyboard_rgb", QJsonObject{{"mode", mode}, {"rgb", rgb}, {"speed", speed}}}});
}

// A saved keyboard state (from a backup), or HardwareError
QJsonObject checkSaved(const QJsonValue &saved) {
    if (!saved.isObject() || !saved.toObject()["rgb"].isArray()) throw HardwareError{QStringLiteral("keyboard lighting is malformed")};
    const QJsonObject o = saved.toObject();
    static const QStringList modes{"static", "breathing", "color_cycle", "strobe"};
    if (!o["mode"].isString() || !modes.contains(o["mode"].toString())) {
        QStringList sorted = modes;
        sorted.sort();
        throw HardwareError{QStringLiteral("mode must be one of ") + py::repr(sorted)};
    }
    qint64 c = 0;
    const QJsonArray rgb = o["rgb"].toArray();
    bool good = rgb.size() == 3;
    for (int i = 0; good && i < 3; ++i) good = py::wholeNumber(rgb[i], &c) && c >= 0 && c <= 255;
    if (!good) throw HardwareError{QStringLiteral("rgb must be three integers 0-255")};
    qint64 speed = 0;
    const QJsonValue sp = o.contains(QStringLiteral("speed")) ? o["speed"] : QJsonValue(0);
    if (!py::wholeNumber(sp, &speed) || speed < 0 || speed > 2) throw HardwareError{QStringLiteral("speed must be 0, 1 or 2")};
    return {{"mode", o["mode"]}, {"rgb", o["rgb"]}, {"speed", sp}};
}

// Re-apply the last saved colours (boot, resume): the hardware can't be read back, and the firmware may not keep them.
QJsonObject enforce() {
    if (!available()) return {};
    const QJsonObject saved = config::get().value(QStringLiteral("keyboard_rgb")).toObject();
    if (saved.isEmpty()) return {};
    try {
        if (!saved.contains(QStringLiteral("mode")) || !saved.contains(QStringLiteral("rgb")) || !saved.contains(QStringLiteral("speed")))
            return {{"keyboard_rgb", QStringLiteral("error: 'mode'")}};
        set(saved["mode"].toString(), saved["rgb"].toArray(), saved["speed"]);
        config::update({{"keyboard_rgb", saved}});   // set() saves what it was given: put back exactly what was there
        return {{"keyboard_rgb", QStringLiteral("ok")}};
    } catch (const HardwareError &e) {
        return {{"keyboard_rgb", QStringLiteral("error: ") + e.message}};
    }
}

}  // namespace keyboard
