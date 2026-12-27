#include "hardware/settings.h"

#include "base/jsonutil.h"
#include "base/pyformat.h"
#include "base/tools.h"
#include "hardware/sysfs.h"

#include <QJsonArray>

using sysfs::read;
using sysfs::readInt;

static const QString ARMOURY = QStringLiteral("sys/class/firmware-attributes/asus-armoury/attributes");
static const QString CPUFREQ = QStringLiteral("sys/devices/system/cpu");

bool Setting::available() const {
    const QStringList p = paths();
    if (p.isEmpty()) return false;
    for (const QString &x : p)
        if (!sysfs::exists(x)) return false;
    return true;
}

QJsonValue Setting::get() const {
    const QStringList p = paths();
    if (p.isEmpty()) return QJsonValue::Null;
    const auto raw = read(p.first());
    if (!raw) return QJsonValue::Null;
    if (hasFromRaw) return fromRaw(*raw);
    if (kind == QLatin1String("int")) {
        bool ok = false;
        const qint64 n = raw->toLongLong(&ok);
        return ok ? QJsonValue(n) : QJsonValue::Null;
    }
    if (kind == QLatin1String("bool")) {
        const bool on = *raw == QLatin1String("1") || *raw == QLatin1String("Y") || *raw == QLatin1String("y") ||
                        *raw == QLatin1String("on");
        return on != (inverted && inverted(p.first()));
    }
    return *raw;
}

QJsonObject Setting::describe() const {
    QJsonObject d{{"key", key},
                  {"label", label},
                  {"group", group},
                  {"kind", kind},
                  {"unit", unit},
                  {"help", help},
                  {"keywords", QJsonArray::fromStringList(keywords)}};
    const bool avail = available();
    d["available"] = avail;
    d["value"] = avail ? get() : QJsonValue(QJsonValue::Null);
    if (choices) d["choices"] = QJsonArray::fromStringList(choices());
    std::optional<qint64> lo, hi;
    if (min) {
        lo = min();
        d["min"] = json::orNull(lo);
    }
    if (max) {
        hi = max();
        d["max"] = json::orNull(hi);
    }
    if (defaultValue) d["default"] = defaultValue();
    // firmware can pin a range (e.g. GPU Dynamic Boost is 0-0 W on battery)
    d["locked"] = kind == QLatin1String("int") && lo && lo == hi;
    return d;
}

QJsonValue Setting::validate(const QJsonValue &value) const {
    if (kind == QLatin1String("bool")) {
        if (value.isBool()) return value;
        if (value.isDouble() && (value.toDouble() == 0.0 || value.toDouble() == 1.0)) return value.toDouble() == 1.0;
        throw SettingError{key + QStringLiteral(": expected true/false")};
    }
    if (kind == QLatin1String("int")) {
        qint64 n = 0;
        if (!py::wholeNumber(value, &n)) throw SettingError{key + QStringLiteral(": expected an integer")};
        const auto lo = min ? min() : std::nullopt;
        const auto hi = max ? max() : std::nullopt;
        if (lo && n < *lo) throw SettingError{QStringLiteral("%1: %2 is below minimum %3").arg(key).arg(n).arg(*lo)};
        if (hi && n > *hi) throw SettingError{QStringLiteral("%1: %2 is above maximum %3").arg(key).arg(n).arg(*hi)};
        return n;
    }
    if (kind == QLatin1String("choice")) {
        const QStringList opts = choices ? choices() : QStringList();
        if (!value.isString() || !opts.contains(value.toString()))
            throw SettingError{QStringLiteral("%1: '%2' not one of %3").arg(key, py::str(value), py::repr(opts))};
        return value;
    }
    throw SettingError{key + QStringLiteral(": unknown kind")};
}

void Setting::set(const QJsonValue &input) const {
    if (!available()) throw SettingError{key + QStringLiteral(": not supported on this machine")};
    if (kind == QLatin1String("int") && min && max) {
        const auto lo = min(), hi = max();
        if (lo && lo == hi)
            throw SettingError{QStringLiteral("%1 is fixed at %2%3 by the firmware right now "
                                              "(ASUS locks some limits on battery - plug in the charger to change it)")
                                   .arg(label)
                                   .arg(*lo)
                                   .arg(unit)};
    }
    const QJsonValue value = validate(input);
    QStringList errors;
    const QStringList all = paths();
    for (const QString &path : all) {
        QString raw;
        if (kind == QLatin1String("bool"))
            raw = value.toBool() != (inverted && inverted(path)) ? QStringLiteral("1") : QStringLiteral("0");
        else if (kind == QLatin1String("int"))
            raw = QString::number(static_cast<qint64>(value.toDouble()) * factor);
        else
            raw = value.toString();
        const QString err = sysfs::write(path, raw);
        if (!err.isEmpty()) errors << path + QStringLiteral(": ") + err;
    }
    if (!errors.isEmpty() && errors.size() == all.size())
        throw SettingError{QStringLiteral("%1: write failed (%2)").arg(key, errors.first())};
}

static Setting armoury(const QString &attr, const QString &key, const QString &label, const QString &group,
                       const QString &unit, const QString &help, const QStringList &keywords, bool isBool = false,
                       const QString &legacy = {}) {
    const QString base = ARMOURY + QLatin1Char('/') + attr;
    Setting s;
    s.key = key;
    s.label = label;
    s.group = group;
    s.kind = isBool ? QStringLiteral("bool") : QStringLiteral("int");
    s.unit = unit;
    s.help = help;
    s.keywords = keywords;
    s.paths = [=]() -> QStringList {
        if (sysfs::exists(base + QStringLiteral("/current_value"))) return {base + QStringLiteral("/current_value")};
        if (!legacy.isEmpty() && isBool && sysfs::exists(QStringLiteral("sys/devices/platform/asus-nb-wmi/") + legacy))
            return {QStringLiteral("sys/devices/platform/asus-nb-wmi/") + legacy};
        return {};
    };
    if (!isBool) {
        s.min = [=] { return readInt(base + QStringLiteral("/min_value")); };
        s.max = [=] { return readInt(base + QStringLiteral("/max_value")); };
        s.defaultValue = [=] { return json::orNull(readInt(base + QStringLiteral("/default_value"))); };
    }
    return s;
}

static std::optional<qint64> maxFreqKhz() {
    // amd_pstate_max_freq is the real boost ceiling; cpuinfo_max_freq drops to nominal while boost is off.
    auto v = readInt(CPUFREQ + QStringLiteral("/cpu0/cpufreq/amd_pstate_max_freq"));
    if (v && *v) return v;
    return readInt(CPUFREQ + QStringLiteral("/cpu0/cpufreq/cpuinfo_max_freq"));
}
static std::optional<qint64> minFreqKhz() {
    return readInt(CPUFREQ + QStringLiteral("/cpu0/cpufreq/cpuinfo_min_freq"));
}
static std::optional<qint64> defaultMinFreqKhz() {
    // amd-pstate starts the minimum at the lowest efficient clock, not the absolute floor
    auto v = readInt(CPUFREQ + QStringLiteral("/cpu0/cpufreq/amd_pstate_lowest_nonlinear_freq"));
    if (v && *v) return v;
    return minFreqKhz();
}
static qint64 orDefault(const std::optional<qint64> &v, qint64 d) { return v && *v ? *v : d; }

// The energy preference the OS picks for the current performance mode (power-profiles-daemon sets it with every mode).
static QJsonValue defaultEpp() {
    if (!tools::onPath(QStringLiteral("powerprofilesctl"))) return QStringLiteral("balance_performance");
    const QString prof =
        read(QStringLiteral("sys/firmware/acpi/platform_profile")).value_or(QStringLiteral("balanced"));
    if (prof == QLatin1String("performance") || prof == QLatin1String("balanced-performance"))
        return QStringLiteral("performance");
    if (prof == QLatin1String("quiet") || prof == QLatin1String("low-power") || prof == QLatin1String("cool"))
        return QStringLiteral("power");
    return sysfs::onAc() ? QStringLiteral("balance_performance") : QStringLiteral("balance_power");
}

static Setting performanceMode() {
    Setting s;
    s.key = QStringLiteral("platform_profile");
    s.label = QStringLiteral("Performance mode");
    s.group = QStringLiteral("power");
    s.kind = QStringLiteral("choice");
    s.paths = [] { return QStringList{QStringLiteral("sys/firmware/acpi/platform_profile")}; };
    s.choices = [] {
        return read(QStringLiteral("sys/firmware/acpi/platform_profile_choices"))
            .value_or(QString())
            .split(QLatin1Char(' '), Qt::SkipEmptyParts);
    };
    s.help = QStringLiteral("ASUS fan/power mode. Silent = cooler and slower. Same as Fn+F5.");
    s.keywords = {"silent", "quiet", "low-power", "balanced", "performance", "turbo", "fn f5", "mode", "fan"};
    s.defaultValue = [] {
        return QJsonValue(sysfs::onAc() ? QStringLiteral("performance") : QStringLiteral("balanced"));
    };
    return s;
}

static Setting energyPreference() {
    Setting s;
    s.key = QStringLiteral("epp");
    s.label = QStringLiteral("CPU energy preference");
    s.group = QStringLiteral("cpu");
    s.kind = QStringLiteral("choice");
    s.paths = [] { return sysfs::cpuPolicies(QStringLiteral("energy_performance_preference")); };
    s.choices = [] {
        QStringList out;
        for (const QString &c : read(CPUFREQ + QStringLiteral("/cpu0/cpufreq/energy_performance_available_preferences"))
                                    .value_or(QString())
                                    .split(QLatin1Char(' '), Qt::SkipEmptyParts))
            if (c != QLatin1String("custom")) out << c;
        return out;
    };
    s.help = QStringLiteral("Hint to the CPU on how aggressively to raise clocks. 'power' saves most energy/heat.");
    s.keywords = {"epp", "energy", "efficiency", "power saving", "battery"};
    s.defaultValue = defaultEpp;
    return s;
}

static Setting cpuBoost() {
    Setting s;
    s.key = QStringLiteral("cpu_boost");
    s.label = QStringLiteral("CPU boost");
    s.group = QStringLiteral("cpu");
    s.kind = QStringLiteral("bool");
    // per-CPU files first: they are what actually applies (the global file can read 1 while every policy is 0). Intel
    // only has no_turbo.
    s.paths = [] {
        QStringList p = sysfs::cpuPolicies(QStringLiteral("boost"));
        if (sysfs::exists(QStringLiteral("sys/devices/system/cpu/cpufreq/boost")))
            p << QStringLiteral("sys/devices/system/cpu/cpufreq/boost");
        if (!p.isEmpty()) return p;
        if (sysfs::exists(QStringLiteral("sys/devices/system/cpu/intel_pstate/no_turbo")))
            return QStringList{QStringLiteral("sys/devices/system/cpu/intel_pstate/no_turbo")};
        return QStringList();
    };
    s.inverted = [](const QString &path) { return path.endsWith(QLatin1String("no_turbo")); };
    s.help =
        QStringLiteral("Allow the CPU to run above its base clock (Precision Boost / Turbo Boost). Off = much cooler.");
    s.keywords = {"turbo", "boost", "precision boost", "turbo boost", "frequency", "ghz", "heat"};
    s.defaultValue = [] { return QJsonValue(true); };
    return s;
}

// A clock limit: the kernel's files hold kHz, everything else here says MHz
static Setting cpuClock(const QString &file, const QString &key, const QString &label, const QString &help,
                        const QStringList &keywords, const std::function<QJsonValue()> &defaultValue) {
    Setting s;
    s.key = key;
    s.label = label;
    s.group = QStringLiteral("cpu");
    s.kind = QStringLiteral("int");
    s.unit = QStringLiteral("MHz");
    s.paths = [file] { return sysfs::cpuPolicies(file); };
    s.min = [] { return std::optional<qint64>(orDefault(minFreqKhz(), 400000) / 1000); };
    s.max = [] { return std::optional<qint64>(orDefault(maxFreqKhz(), 3100000) / 1000); };
    s.defaultValue = defaultValue;
    s.factor = 1000;
    s.hasFromRaw = true;
    s.fromRaw = [](const QString &raw) {
        bool ok;
        const qint64 n = raw.toLongLong(&ok);
        return ok ? QJsonValue(n / 1000) : QJsonValue(QJsonValue::Null);
    };
    s.help = help;
    s.keywords = keywords;
    return s;
}

static Setting panelOverdrive() {
    Setting s =
        armoury(QStringLiteral("panel_overdrive"), QStringLiteral("panel_overdrive"), QStringLiteral("Panel overdrive"),
                QStringLiteral("display"), QString(),
                QStringLiteral("Faster pixel response on the internal screen (less ghosting)."),
                {"screen", "display", "overdrive", "ghosting", "response time"}, true, QStringLiteral("panel_od"));
    s.hasFromRaw = true;
    s.fromRaw = [](const QString &raw) { return QJsonValue(raw == QLatin1String("1")); };
    return s;
}

static Setting chargeLimit() {
    Setting s;
    s.key = QStringLiteral("charge_limit");
    s.label = QStringLiteral("Battery charge limit");
    s.group = QStringLiteral("battery");
    s.kind = QStringLiteral("int");
    s.unit = QStringLiteral("%");
    s.paths = [] {
        const auto b = sysfs::battery();
        return b ? QStringList{*b + QStringLiteral("/charge_control_end_threshold")} : QStringList();
    };
    s.min = [] { return std::optional<qint64>(20); };
    s.max = [] { return std::optional<qint64>(100); };
    s.defaultValue = [] { return QJsonValue(100); };
    s.help = QStringLiteral("Stop charging at this level. 80% greatly extends battery life when plugged in often.");
    s.keywords = {"battery", "charge", "limit", "health", "80"};
    return s;
}

static Setting keyboardBacklight() {
    Setting s;
    s.key = QStringLiteral("kbd_backlight");
    s.label = QStringLiteral("Keyboard backlight");
    s.group = QStringLiteral("display");
    s.kind = QStringLiteral("int");
    s.paths = [] {
        const auto d = sysfs::kbdBacklightDir();
        return d ? QStringList{*d + QStringLiteral("/brightness")} : QStringList();
    };
    s.min = [] { return std::optional<qint64>(0); };
    s.max = [] {
        const auto d = sysfs::kbdBacklightDir();
        return std::optional<qint64>(d ? readInt(*d + QStringLiteral("/max_brightness")).value_or(3) : 3);
    };
    s.help = QStringLiteral("Keyboard light level.");
    s.keywords = {"keyboard", "light", "rgb", "backlight"};
    return s;
}

static Setting screenBrightness() {
    Setting s;
    s.key = QStringLiteral("screen_brightness");
    s.label = QStringLiteral("Screen brightness");
    s.group = QStringLiteral("display");
    s.kind = QStringLiteral("int");
    s.paths = [] {
        const auto d = sysfs::firstBacklight();
        return d ? QStringList{*d + QStringLiteral("/brightness")} : QStringList();
    };
    s.min = [] { return std::optional<qint64>(1); };
    s.max = [] {
        const auto d = sysfs::firstBacklight();
        return std::optional<qint64>(d ? readInt(*d + QStringLiteral("/max_brightness")).value_or(100) : 100);
    };
    s.help = QStringLiteral("Internal display brightness.");
    s.keywords = {"screen", "brightness", "display", "dim"};
    return s;
}

// In the order the API lists them
static std::vector<Setting> build() {
    return {
        performanceMode(),
        energyPreference(),
        cpuBoost(),
        cpuClock(QStringLiteral("scaling_max_freq"), QStringLiteral("cpu_max_mhz"), QStringLiteral("Max CPU frequency"),
                 QStringLiteral("Cap the CPU clock. Lower = less heat and power. Values above base need boost on."),
                 {"ghz", "mhz", "frequency", "clock", "limit", "cap", "underclock", "speed"},
                 [] { return QJsonValue(orDefault(maxFreqKhz(), 3100000) / 1000); }),
        cpuClock(QStringLiteral("scaling_min_freq"), QStringLiteral("cpu_min_mhz"), QStringLiteral("Min CPU frequency"),
                 QStringLiteral("Lowest clock the CPU may idle at. Leave at minimum normally."),
                 {"ghz", "mhz", "frequency", "idle"},
                 [] { return QJsonValue(orDefault(defaultMinFreqKhz(), 400000) / 1000); }),
        armoury(QStringLiteral("ppt_pl1_spl"), QStringLiteral("ppt_pl1"), QStringLiteral("CPU sustained power (PL1)"),
                QStringLiteral("power"), QStringLiteral("W"),
                QStringLiteral("Long-term CPU power limit. Lower = cooler, quieter, slower."),
                {"tdp", "watts", "power limit", "spl", "ppt"}),
        armoury(QStringLiteral("ppt_pl2_sppt"), QStringLiteral("ppt_pl2"),
                QStringLiteral("CPU short boost power (PL2)"), QStringLiteral("power"), QStringLiteral("W"),
                QStringLiteral("Power allowed for short bursts (~2 min)."),
                {"tdp", "watts", "power limit", "sppt", "ppt", "burst"}),
        armoury(QStringLiteral("ppt_pl3_fppt"), QStringLiteral("ppt_pl3"), QStringLiteral("CPU peak power (PL3)"),
                QStringLiteral("power"), QStringLiteral("W"),
                QStringLiteral("Power allowed for very short spikes (seconds)."),
                {"tdp", "watts", "power limit", "fppt", "ppt", "spike"}),
        armoury(QStringLiteral("nv_dynamic_boost"), QStringLiteral("gpu_dynamic_boost"),
                QStringLiteral("GPU Dynamic Boost"), QStringLiteral("gpu"), QStringLiteral("W"),
                QStringLiteral("Extra watts the NVIDIA GPU can borrow from the CPU budget."),
                {"nvidia", "rtx", "dynamic boost", "gpu power", "watts"}),
        armoury(QStringLiteral("nv_temp_target"), QStringLiteral("gpu_temp_target"),
                QStringLiteral("GPU temperature target"), QStringLiteral("gpu"), QStringLiteral("°C"),
                QStringLiteral("GPU slows down to stay under this temperature."),
                {"nvidia", "rtx", "temperature", "thermal", "throttle"}),
        panelOverdrive(),
        chargeLimit(),
        keyboardBacklight(),
        screenBrightness(),
    };
}

namespace settings {

const std::vector<Setting> &all() {
    static const std::vector<Setting> list = build();
    return list;
}

const Setting *find(const QString &key) {
    for (const Setting &s : all())
        if (s.key == key) return &s;
    return nullptr;
}

QJsonArray describeAll() {
    QJsonArray out;
    for (const Setting &s : all()) out.append(s.describe());
    return out;
}

QJsonObject snapshot() {
    QJsonObject out;
    for (const Setting &s : all())
        if (s.available()) out.insert(s.key, s.get());
    return out;
}

QJsonObject set(const QString &key, const QJsonValue &value) {
    const Setting *s = find(key);
    if (!s) throw SettingError{QStringLiteral("unknown setting '%1'").arg(key)};
    s->set(value);
    return s->describe();
}

} // namespace settings
