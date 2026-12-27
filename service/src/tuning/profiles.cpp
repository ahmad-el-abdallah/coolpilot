#include "tuning/profiles.h"

#include "base/config.h"
#include "base/failure.h"
#include "base/jsonutil.h"
#include "base/pyformat.h"
#include "base/timestamp.h"
#include "base/tools.h"
#include "desktop/nightlight.h"
#include "hardware/fans.h"
#include "hardware/keyboard.h"
#include "hardware/settings.h"
#include "hardware/sysfs.h"
#include "tuning/chargelimit.h"
#include "tuning/fanmode.h"
#include "tuning/stability.h"

#include <QFile>
#include <QHash>
#include <QThread>

namespace profiles {

const QString DEFAULT = QStringLiteral("__default__");
const QString MIN = QStringLiteral("__min__");
const QString MAX = QStringLiteral("__max__");
const QString BEFORE_STABILITY = QStringLiteral("_before_stability");

namespace {

// order matters: the platform profile makes firmware reload power limits, fan curves and (via power-profiles-daemon)
// EPP, so it goes first
const QStringList APPLY_ORDER{
    "platform_profile", "cpu_boost",       "cpu_max_mhz",   "cpu_min_mhz",       "epp",
    "ppt_pl1",          "ppt_pl2",         "ppt_pl3",       "gpu_dynamic_boost", "gpu_temp_target",
    "charge_limit",     "panel_overdrive", "kbd_backlight", "screen_brightness"};

const QStringList BUILTIN_ORDER{"Stability", "Quiet", "Balanced", "Performance", "Gaming", "Factory defaults"};

// The built-in profiles except Stability, which depends on its own page: stability::profile()
QJsonObject builtin(const QString &name) {
    if (name == QLatin1String("Quiet"))
        return {{"description", "Silent fans, power-saving CPU, boost still allowed."},
                {"settings",
                 QJsonObject{
                     {"platform_profile", "quiet"}, {"epp", "power"}, {"cpu_boost", true}, {"cpu_max_mhz", DEFAULT}}}};
    if (name == QLatin1String("Balanced"))
        return {{"description", "ASUS default everyday mode."},
                {"settings", QJsonObject{{"platform_profile", "balanced"},
                                         {"epp", "balance_performance"},
                                         {"cpu_boost", true},
                                         {"cpu_max_mhz", DEFAULT}}}};
    if (name == QLatin1String("Performance"))
        return {{"description", "Maximum speed, loud fans, most heat."},
                {"settings", QJsonObject{{"platform_profile", "performance"},
                                         {"epp", "performance"},
                                         {"cpu_boost", true},
                                         {"cpu_max_mhz", DEFAULT},
                                         {"ppt_pl1", DEFAULT},
                                         {"ppt_pl2", DEFAULT},
                                         {"ppt_pl3", DEFAULT},
                                         {"gpu_dynamic_boost", DEFAULT},
                                         {"gpu_temp_target", DEFAULT}}}};
    if (name == QLatin1String("Gaming"))
        return {{"description", "Best performance: Turbo mode, full CPU boost and speed, the highest power limits the "
                                "firmware allows, maximum GPU boost "
                                "and a cooler fan curve. Loud and hot - keep the laptop still on a desk, especially if "
                                "it has freezing problems."},
                {"settings", QJsonObject{{"platform_profile", "performance"},
                                         {"epp", "performance"},
                                         {"cpu_boost", true},
                                         {"cpu_max_mhz", DEFAULT},
                                         {"cpu_min_mhz", DEFAULT},
                                         {"ppt_pl1", MAX},
                                         {"ppt_pl2", MAX},
                                         {"ppt_pl3", MAX},
                                         {"gpu_dynamic_boost", MAX},
                                         {"gpu_temp_target", MAX}}},
                {"fans_preset", "cool"}};
    if (name == QLatin1String("Factory defaults")) {
        QJsonObject s;
        for (const char *k : {"platform_profile", "epp", "cpu_boost", "cpu_max_mhz", "cpu_min_mhz", "ppt_pl1",
                              "ppt_pl2", "ppt_pl3", "gpu_dynamic_boost", "gpu_temp_target", "charge_limit"})
            s.insert(QString::fromLatin1(k), DEFAULT);
        return {{"description", "Undo everything, like the first boot: Balanced on battery and Turbo on the charger "
                                "(switches by itself when you plug in), "
                                "firmware power limits, full CPU speed, automatic fans, 100% charge."},
                {"settings", s},
                {"fans", "reset"}};
    }
    return {};
}

// models name the modes differently (e.g. "low-power" instead of "quiet")
QStringList aliases(const QString &mode) {
    static const QHash<QString, QStringList> a{{"quiet", {"low-power", "cool"}},
                                               {"low-power", {"quiet", "cool"}},
                                               {"cool", {"quiet", "low-power"}},
                                               {"performance", {"balanced-performance"}}};
    return a.value(mode);
}

} // namespace

bool isBuiltin(const QString &name) { return BUILTIN_ORDER.contains(name); }

QJsonObject builtinSettings(const QString &name) { return builtin(name)["settings"].toObject(); }

QJsonObject userProfiles() { return config::load(QStringLiteral("profiles.json"), QJsonObject()).toObject(); }

QJsonObject visibleProfiles() {
    QJsonObject out;
    const QJsonObject all = userProfiles();
    for (auto it = all.begin(); it != all.end(); ++it)
        if (!it.key().startsWith(QLatin1Char('_'))) out.insert(it.key(), it.value());
    return out;
}

std::optional<QJsonObject> get(const QString &name) {
    if (name == QLatin1String("Stability")) return stability::profile();
    if (isBuiltin(name)) return builtin(name);
    const QJsonObject user = userProfiles();
    if (user.contains(name) && user[name].isObject()) return user[name].toObject();
    return std::nullopt;
}

QJsonArray list() {
    const QJsonObject cfg = config::get();
    QJsonArray out;
    auto finish = [&](QJsonObject p, const QString &name, bool isBuiltin) {
        p["name"] = name;
        p["builtin"] = isBuiltin;
        p["boot"] = cfg.contains(QStringLiteral("boot_profile")) && cfg["boot_profile"].toString() == name;
        p["active"] = name == QLatin1String("Stability") ? stability::isOn()
                                                         : (cfg.contains(QStringLiteral("active_profile")) &&
                                                            cfg["active_profile"].toString() == name);
        out.append(p);
    };
    for (const QString &name : BUILTIN_ORDER) finish(*get(name), name, true);
    // in the order they were made (profiles.json keeps its keys in that order; a JSON object here is sorted, so
    // `created` says it)
    const QJsonObject user = visibleProfiles();
    QStringList names = user.keys();
    std::stable_sort(names.begin(), names.end(), [&](const QString &a, const QString &b) {
        return user[a].toObject()["created"].toDouble() < user[b].toObject()["created"].toDouble();
    });
    for (const QString &name : names) finish(user[name].toObject(), name, false);
    return out;
}

void saveCurrent(const QString &rawName, const QString &description, bool includeFans) {
    const QString name = rawName.trimmed();
    if (name.isEmpty() || name.size() > 40) throw Failure{QStringLiteral("profile name must be 1-40 characters")};
    if (isBuiltin(name)) throw Failure{QStringLiteral("that name is used by a built-in profile")};
    QJsonObject prof{
        {"description", description.left(200)}, {"settings", settings::snapshot()}, {"created", timestamp::now()}};
    if (includeFans && fans::available()) prof["fans"] = fans::currentSpec();
    QJsonObject profs = userProfiles();
    profs[name] = prof;
    config::save(QStringLiteral("profiles.json"), profs);
}

void remove(const QString &name) {
    if (isBuiltin(name)) throw Failure{QStringLiteral("built-in profiles can't be deleted")};
    QJsonObject profs = userProfiles();
    if (!profs.contains(name)) throw Failure{QStringLiteral("no such profile")};
    profs.remove(name);
    config::save(QStringLiteral("profiles.json"), profs);
    const QJsonObject cfg = config::get();
    if (cfg["boot_profile"].toString() == name) config::update({{"boot_profile", QJsonValue::Null}});
}

void setBoot(const std::optional<QString> &name) {
    if (name && !get(*name)) throw Failure{QStringLiteral("no such profile")};
    config::update({{"boot_profile", json::orNull(name)}});
}

QString powerSource() { return sysfs::onAc() ? QStringLiteral("on charger") : QStringLiteral("on battery"); }

bool isOk(const QString &result) {
    return result.startsWith(QLatin1String("ok")) || result.startsWith(QLatin1String("skipped")) ||
           result == QLatin1String("not supported");
}

// Go through power-profiles-daemon when it runs, so it doesn't fight us.
void setPlatformProfile(const QString &value) {
    static const QHash<QString, QString> ppd{{"quiet", "power-saver"},
                                             {"low-power", "power-saver"},
                                             {"cool", "power-saver"},
                                             {"balanced", "balanced"},
                                             {"performance", "performance"}};
    if (ppd.contains(value) &&
        tools::status(QStringLiteral("powerprofilesctl"), {QStringLiteral("set"), ppd[value]}, 5000) == 0) {
        QThread::msleep(400); // let the daemon finish writing EPP and the platform profile
        if (settings::find(QStringLiteral("platform_profile"))->get() == value) return;
    }
    settings::set(QStringLiteral("platform_profile"), value);
    QThread::msleep(200);
}

// Turn a stored profile value into what to write right now. Firmware ranges change with the power source (GPU Dynamic
// Boost is 0-0 W on battery, CPU limits max 65 W instead of 80 W), so whole numbers are fitted into the live range.
// Throws Skip when nothing should be written.
std::pair<QJsonValue, QString> resolve(const QString &key, const QJsonValue &input) {
    const Setting *s = settings::find(key);
    QJsonValue value = input;
    if (value.isString() && value.toString() == DEFAULT) {
        value = s->defaultValue ? s->defaultValue() : QJsonValue(QJsonValue::Null);
        if (value.isNull()) throw Skip{QStringLiteral("no default")};
    }
    QString note;
    if (key == QLatin1String("charge_limit") &&
        chargeLimit::fullOnceActive()) // "charge to 100% once" wins until the battery is full
        return {100, QStringLiteral(": 100% for one full charge")};
    if (key == QLatin1String("platform_profile")) {
        const QStringList opts = s->choices ? s->choices() : QStringList();
        const QString v = value.toString();
        if (!value.isString() || !opts.contains(v)) {
            QString alt;
            for (const QString &a : aliases(v))
                if (opts.contains(a)) {
                    alt = a;
                    break;
                }
            if (alt.isEmpty()) throw Skip{QStringLiteral("'%1' mode doesn't exist on this laptop").arg(py::str(value))};
            value = alt;
        }
    }
    if (s->kind == QLatin1String("int")) {
        const auto lo = s->min ? s->min() : std::nullopt;
        const auto hi = s->max ? s->max() : std::nullopt;
        if (value.isString() && (value.toString() == MIN || value.toString() == MAX)) {
            const bool wantMin = value.toString() == MIN;
            const auto bound = wantMin ? lo : hi;
            if (!bound)
                throw Skip{
                    QStringLiteral("no %1").arg(wantMin ? QStringLiteral("minimum") : QStringLiteral("maximum"))};
            value = static_cast<double>(*bound);
        }
        if (!value.isDouble()) throw Skip{QStringLiteral("'%1' is not a number").arg(py::str(value))};
        if (lo && hi && *lo == *hi) // pinned by firmware: nothing to write (writing can even fail with EINVAL)
            throw Skip{QStringLiteral("fixed at %1%2 by firmware %3").arg(*lo).arg(s->unit, powerSource())};
        double v = value.toDouble();
        double clamped = v;
        if (lo) clamped = std::max(clamped, static_cast<double>(*lo));
        if (hi) clamped = std::min(clamped, static_cast<double>(*hi));
        if (clamped != v) {
            note = QStringLiteral(": limited to %1%2 %3").arg(static_cast<qint64>(clamped)).arg(s->unit, powerSource());
            value = clamped;
        }
    }
    return {value, note};
}

QJsonObject applySettings(const QJsonObject &input) {
    QJsonObject results;
    bool profileChanged = false;
    QStringList keys;
    for (const QString &k : APPLY_ORDER)
        if (input.contains(k)) keys << k;
    for (auto it = input.begin(); it != input.end(); ++it)
        if (!APPLY_ORDER.contains(it.key())) keys << it.key();
    for (const QString &key : keys) {
        const Setting *s = settings::find(key);
        if (!s) {
            results[key] = QStringLiteral("unknown setting");
            continue;
        }
        if (!s->available()) {
            results[key] = QStringLiteral("not supported");
            continue;
        }
        QJsonValue value;
        QString note;
        try {
            std::tie(value, note) = resolve(key, input[key]);
        } catch (const Skip &e) {
            results[key] = e.why == QLatin1String("no default") ? QStringLiteral("no default")
                                                                : QStringLiteral("skipped: ") + e.why;
            continue;
        }
        try {
            if (key == QLatin1String("platform_profile")) {
                // re-setting the same mode makes firmware reload its power limits and fan curves: leave it alone when
                // it's already right
                if (s->get() != value) {
                    setPlatformProfile(value.toString());
                    profileChanged = true;
                }
            } else if (key == QLatin1String("cpu_max_mhz")) {
                // the max can't go below the current min
                const Setting *minSetting = settings::find(QStringLiteral("cpu_min_mhz"));
                const QJsonValue curMin = minSetting->get();
                if (curMin.isDouble() && curMin.toDouble() != 0 && value.toDouble() < curMin.toDouble())
                    settings::set(QStringLiteral("cpu_min_mhz"), static_cast<double>(*minSetting->min()));
                settings::set(key, value);
            } else {
                settings::set(key, value);
            }
            results[key] = QStringLiteral("ok") + note;
        } catch (const SettingError &e) {
            results[key] = e.message;
        }
    }
    if (profileChanged)
        json::merge(results,
                    fanMode::enforce()); // the firmware just reloaded its own fan curves: put the chosen fan mode back
    return results;
}

QJsonObject applyFans(const QJsonValue &spec) {
    QJsonObject results;
    if (!py::truthy(spec) || !fans::available()) return results;
    if (spec.isString() && spec.toString() == QLatin1String("reset")) {
        for (int n : {1, 2}) {
            try {
                fans::reset(n);
                results[QStringLiteral("fan%1").arg(n)] = QStringLiteral("ok");
            } catch (const HardwareError &e) {
                results[QStringLiteral("fan%1").arg(n)] = e.message;
            }
        }
        return results;
    }
    const QJsonObject o = spec.toObject();
    for (auto it = o.begin(); it != o.end(); ++it) {
        const QString name = QStringLiteral("fan%1").arg(it.key());
        bool isInt = false;
        const int n = it.key().toInt(&isInt);
        const QJsonObject f = it.value().toObject();
        try {
            if (!isInt)
                throw HardwareError{
                    QStringLiteral("invalid literal for int() with base 10: %1").arg(py::repr(it.key()))};
            if (py::truthy(f["custom"])) {
                if (!f.contains(QStringLiteral("points"))) throw HardwareError{QStringLiteral("'points'")};
                fans::setCurve(n, f["points"], true);
            } else {
                fans::setMode(n, false);
            }
            results[name] = QStringLiteral("ok");
        } catch (const HardwareError &e) {
            results[name] = e.message;
        }
    }
    return results;
}

QJsonObject apply(const QString &name) {
    if (name == QLatin1String("Stability")) return stability::turnOn();
    const auto prof = get(name);
    if (!prof) throw Failure{QStringLiteral("no such profile")};
    // a profile's fans become the fan mode, so they stick like the Fans page choice
    QJsonValue spec = (*prof)["fans"];
    const QString preset = (*prof)["fans_preset"].toString();
    const QJsonObject presets = fans::presets();
    if (presets.contains(preset)) spec = fans::bothOnCurve(presets[preset]);
    const bool reset = spec.isString() && spec.toString() == QLatin1String("reset");
    if (reset) {
        config::update({{"fan_mode", "default"}, {"fan_custom", QJsonValue::Null}});
    } else if (py::truthy(spec)) {
        bool any = false;
        const QJsonObject o = spec.toObject();
        for (auto it = o.begin(); it != o.end(); ++it) any = any || py::truthy(it.value().toObject()["custom"]);
        config::update({{"fan_mode", any ? "custom" : "default"}, {"fan_custom", spec}});
    }
    // a profile's charge limit sticks the same way, like the Battery page choice
    const QJsonObject settingsOf = (*prof)["settings"].toObject();
    if (settingsOf.contains(QStringLiteral("charge_limit")))
        config::update({{"charge_limit_boot", settingsOf["charge_limit"]}});
    // choosing another profile ends Stability mode (without restoring anything)
    config::update(
        {{"active_profile", name.startsWith(QLatin1Char('_')) ? QJsonValue(QJsonValue::Null) : QJsonValue(name)},
         {"stability_on", false}});
    QJsonObject results = applySettings(settingsOf);
    if (reset) json::merge(results, applyFans(QStringLiteral("reset")));
    json::merge(results, fanMode::enforce());
    return results;
}

// At boot: the "apply at boot" profile. With reapply (after sleep, or when the charger is plugged or unplugged):
// Stability mode if it's on, else the last applied profile, else the boot one. The fan mode, keyboard colours and
// charge limit are always put back. (The night light isn't: hyprsunset keeps it by itself, in the user's session.)
QJsonObject applyBoot(bool reapply) {
    const QJsonObject cfg = config::get();
    QJsonObject results;
    if (reapply && stability::isOn()) {
        results = apply(QStringLiteral("Stability"));
    } else {
        if (!reapply && stability::isOn() && cfg["boot_profile"].toString() != QLatin1String("Stability"))
            config::update(
                {{"stability_on", false},
                 {"active_profile",
                  QJsonValue::Null}}); // the reboot reset the hardware and Stability isn't set to apply at boot
        QString name = reapply ? cfg["active_profile"].toString() : QString();
        if (name.isEmpty()) name = cfg["boot_profile"].toString();
        if (!name.isEmpty() && get(name)) results = apply(name);
    }
    json::merge(results, fanMode::enforce());
    json::merge(results, keyboard::enforce());
    json::merge(results, nightLight::enforce());
    json::merge(results, chargeLimit::enforceBootLimit());
    return results;
}

// Everything back to how the laptop was on first boot: firmware defaults, automatic fans, Stability mode off and its
// setup back to recommended, nothing applied at boot. Saved profiles are kept unless asked.
QJsonObject factoryReset(bool deleteProfiles) {
    QFile::remove(config::path(stability::FILE));
    config::save(QStringLiteral("profiles.json"), deleteProfiles ? QJsonObject() : visibleProfiles());
    // "Factory defaults" stays the active profile, so plugging in or unplugging re-applies it and the performance mode
    // follows the charger
    config::update({{"stability_on", false},
                    {"active_profile", "Factory defaults"},
                    {"boot_profile", QJsonValue::Null},
                    {"fan_mode", "default"},
                    {"fan_custom", QJsonValue::Null},
                    {"charge_full_once", QJsonValue::Null},
                    {"charge_limit_boot", QJsonValue::Null}});
    QJsonObject results = applySettings(builtinSettings(QStringLiteral("Factory defaults")));
    json::merge(results, applyFans(QStringLiteral("reset")));
    return results;
}

} // namespace profiles
