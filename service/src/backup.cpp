#include "tuning.h"

#include "config.h"
#include "hardware.h"
#include "pyformat.h"
#include "session.h"
#include "settings.h"

#include <QDateTime>

// Export and import CoolPilot's choices as one JSON file: saved profiles, the Stability setup and preferences. Values are checked for type,
// not against this laptop's live ranges: they're fitted into the firmware's range when applied, like any profile. Things that only make
// sense on the machine that made them (crash ids, the charge-once timer, the token) are never exported.
namespace backup {

static const QString FORMAT = QStringLiteral("coolpilot-backup");
static constexpr int VERSION = 1;
static const QStringList PARTS{"profiles", "stability", "preferences"};
static const QStringList PREFERENCE_KEYS{"boot_profile", "active_profile", "stability_on", "fan_mode", "fan_custom", "charge_limit_boot",
                                         "keyboard_rgb", "nightlight", "blackbox", "alerts", "warranty", "report_symptoms"};
static const QStringList BUILTIN_NAMES{"Stability", "Quiet", "Balanced", "Performance", "Gaming", "Factory defaults"};
static const QStringList STABILITY_KEYS{"platform_profile", "cpu_boost", "cpu_max_mhz", "epp", "ppt_pl1", "ppt_pl2", "ppt_pl3", "gpu_dynamic_boost", "gpu_temp_target", "charge_limit"};
static const QStringList FAN_MODES{"default", "stability", "performance", "custom"};

static double now() { return static_cast<double>(QDateTime::currentMSecsSinceEpoch()) / 1000.0; }

QJsonObject exportAll() {
    const QJsonObject cfg = config::get();
    QJsonObject mine;
    const QJsonObject user = profiles::userProfiles();
    for (auto it = user.begin(); it != user.end(); ++it)
        if (!it.key().startsWith(QLatin1Char('_'))) mine.insert(it.key(), it.value());
    QJsonObject prefs;
    for (const QString &k : PREFERENCE_KEYS)
        if (cfg.contains(k)) prefs.insert(k, cfg[k]);
    return {{"format", FORMAT}, {"version", VERSION}, {"exported", now()}, {"device", device::name()}, {"profiles", mine},
            {"stability", stability::storedConfig()}, {"preferences", prefs}};
}

// a setting value that's the right type for its setting (the range is fitted when applied)
static QJsonValue checkedValue(const QString &key, const QJsonValue &value) {
    const Setting *s = settings::find(key);
    if (!s) throw Failure{QStringLiteral("unknown setting")};
    if (value.isString() && (value.toString() == profiles::DEFAULT || value.toString() == profiles::MIN || value.toString() == profiles::MAX)) return value;
    qint64 n = 0;
    if (s->kind == QLatin1String("bool") && value.isBool()) return value;
    if (s->kind == QLatin1String("int") && py::wholeNumber(value, &n) && n >= 0 && n <= 10000000) return value;
    if (s->kind == QLatin1String("choice") && value.isString()) {
        const QString v = value.toString();
        QString plain = v;
        plain.remove(QLatin1Char('_')).remove(QLatin1Char('-'));
        bool alnum = !plain.isEmpty();
        for (const QChar c : plain) alnum = alnum && c.isLetterOrNumber();
        if (!v.isEmpty() && v.size() <= 40 && alnum) return value;
    }
    throw Failure{QStringLiteral("'%1' isn't a valid value").arg(py::str(value))};
}

static QJsonValue checkedFanSpec(const QJsonValue &spec, const QString &where, QStringList &warn) {
    if (spec.isString() && spec.toString() == QLatin1String("reset")) return spec;
    if (!spec.isObject()) throw Failure{where + QStringLiteral(": fan curves are malformed")};
    QJsonObject out;
    const QJsonObject o = spec.toObject();
    for (auto it = o.begin(); it != o.end(); ++it) {
        if ((it.key() != QLatin1String("1") && it.key() != QLatin1String("2")) || !it.value().isObject()) {
            warn << QStringLiteral("%1: skipped unknown fan %2").arg(where, it.key());
            continue;
        }
        const QJsonObject f = it.value().toObject();
        if (!py::truthy(f["custom"])) {
            out[it.key()] = QJsonObject{{"custom", false}};
            continue;
        }
        try {
            out[it.key()] = QJsonObject{{"custom", true}, {"points", fans::checkPoints(f["points"])}};
        } catch (const HardwareError &e) {
            warn << QStringLiteral("%1: fan %2 skipped (%3)").arg(where, it.key(), e.message);
        }
    }
    return out.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(out);
}

static QJsonObject checkedProfiles(const QJsonValue &data, QStringList &warn) {
    if (!data.isObject()) throw Failure{QStringLiteral("profiles are malformed")};
    QJsonObject out;
    const QJsonObject all = data.toObject();
    for (auto it = all.begin(); it != all.end(); ++it) {
        const QString name = it.key();
        if (name.trimmed().isEmpty() || name.trimmed().size() > 40 || name.startsWith(QLatin1Char('_'))) {
            warn << QStringLiteral("skipped a profile with an invalid name (%1)").arg(py::repr(name.left(40)));
            continue;
        }
        if (BUILTIN_NAMES.contains(name)) {
            warn << QStringLiteral("skipped “%1”: that name belongs to a built-in profile").arg(name);
            continue;
        }
        if (!it.value().isObject() || (it.value().toObject().contains(QStringLiteral("settings")) && !it.value().toObject()["settings"].isObject())) {
            warn << QStringLiteral("skipped “%1”: malformed").arg(name);
            continue;
        }
        const QJsonObject p = it.value().toObject();
        QJsonObject settingsOut;
        const QJsonObject given = p["settings"].toObject();
        for (auto s = given.begin(); s != given.end(); ++s) {
            try {
                settingsOut.insert(s.key(), checkedValue(s.key(), s.value()));
            } catch (const Failure &e) {
                warn << QStringLiteral("“%1”: %2 skipped (%3)").arg(name, s.key(), e.message);
            }
        }
        const QJsonValue desc = p["description"];
        QJsonObject prof{{"description", py::truthy(desc) ? py::str(desc).left(200) : QString()}, {"settings", settingsOut},
                         {"created", p["created"].isDouble() ? p["created"] : QJsonValue(now())}};
        if (!p["fans"].isNull() && !p["fans"].isUndefined()) {
            const QJsonValue spec = checkedFanSpec(p["fans"], QStringLiteral("“%1”").arg(name), warn);
            if (py::truthy(spec)) prof["fans"] = spec;
        }
        if (p["fans_preset"].isString() && fans::presetsObject().contains(p["fans_preset"].toString())) prof["fans_preset"] = p["fans_preset"];
        out[name] = prof;
    }
    return out;
}

static QJsonObject checkedStability(const QJsonValue &data, QStringList &warn) {
    if (!data.isObject()) throw Failure{QStringLiteral("the Stability setup is malformed")};
    const QJsonObject in = data.toObject();
    QJsonObject items;
    const QJsonObject given = py::truthy(in["items"]) ? in["items"].toObject() : QJsonObject();
    for (auto it = given.begin(); it != given.end(); ++it) {
        if (!STABILITY_KEYS.contains(it.key()) || !it.value().isObject()) {
            warn << QStringLiteral("Stability: skipped unknown item %1").arg(it.key());
            continue;
        }
        const QJsonObject item = it.value().toObject();
        QJsonObject clean;
        if (item["enabled"].isBool()) clean["enabled"] = item["enabled"];
        if (item.contains(QStringLiteral("value"))) {
            try {
                clean["value"] = checkedValue(it.key(), item["value"]);
            } catch (const Failure &e) {
                warn << QStringLiteral("Stability: %1 value skipped (%2)").arg(it.key(), e.message);
            }
        }
        if (!clean.isEmpty()) items[it.key()] = clean;
    }
    QJsonObject out{{"items", items}};
    if (in["fans"].isObject()) {
        const QJsonObject f = in["fans"].toObject();
        QJsonObject clean;
        if (f["enabled"].isBool()) clean["enabled"] = f["enabled"];
        if (f["preset"].isString() && fans::presetsObject().contains(f["preset"].toString())) clean["preset"] = f["preset"];
        if (!clean.isEmpty()) out["fans"] = clean;
    }
    return out;
}

static QJsonObject checkedPreferences(const QJsonValue &data, QStringList &warn) {
    if (!data.isObject()) throw Failure{QStringLiteral("preferences are malformed")};
    const QJsonObject in = data.toObject();
    QJsonObject out;
    for (const char *k : {"boot_profile", "active_profile"})
        if (in[QLatin1String(k)].isString() && in[QLatin1String(k)].toString().size() <= 40) out[QLatin1String(k)] = in[QLatin1String(k)];
    for (const char *k : {"stability_on", "blackbox"})
        if (in[QLatin1String(k)].isBool()) out[QLatin1String(k)] = in[QLatin1String(k)];
    if (in["fan_mode"].isString() && FAN_MODES.contains(in["fan_mode"].toString())) out["fan_mode"] = in["fan_mode"];
    if (!in["fan_custom"].isNull() && !in["fan_custom"].isUndefined()) {
        const QJsonValue spec = checkedFanSpec(in["fan_custom"], QStringLiteral("custom fan curves"), warn);
        out["fan_custom"] = spec;
    }
    struct Check { const char *key, *label; };
    for (const Check &c : {Check{"charge_limit_boot", "charge limit"}, Check{"keyboard_rgb", "keyboard lighting"}, Check{"nightlight", "night light"}}) {
        const QJsonValue v = in[QLatin1String(c.key)];
        if (v.isNull() || v.isUndefined()) continue;
        try {
            if (QLatin1String(c.key) == QLatin1String("charge_limit_boot")) out[QLatin1String(c.key)] = checkedValue(QStringLiteral("charge_limit"), v);
            else if (QLatin1String(c.key) == QLatin1String("keyboard_rgb")) out[QLatin1String(c.key)] = keyboard::checkSaved(v);
            else out[QLatin1String(c.key)] = nightLight::checkSaved(v);
        } catch (const Failure &e) {
            warn << QStringLiteral("%1 skipped (%2)").arg(QLatin1String(c.label), e.message);
        } catch (const HardwareError &e) {
            warn << QStringLiteral("%1 skipped (%2)").arg(QLatin1String(c.label), e.message);
        }
    }
    if (in["alerts"].isObject()) {
        try {
            const QJsonObject a = in["alerts"].toObject();
            QJsonObject items;
            const QJsonObject given = a["items"].toObject();
            for (auto it = given.begin(); it != given.end(); ++it)
                if (alerts::isKind(it.key())) items.insert(it.key(), it.value());  // drop removed alerts
            out["alerts"] = alerts::normalize({{"enabled", a.contains(QStringLiteral("enabled")) ? a["enabled"] : QJsonValue(true)}, {"items", items}});
        } catch (const Failure &e) {
            warn << QStringLiteral("alerts skipped (%1)").arg(e.message);
        }
    }
    if (in["warranty"].isObject()) {
        const QJsonObject w = in["warranty"].toObject();
        QJsonObject clean;
        for (const char *k : {"start", "end", "territory", "note"})
            if (w[QLatin1String(k)].isString() && !w[QLatin1String(k)].toString().isEmpty()) clean[QLatin1String(k)] = w[QLatin1String(k)].toString().left(120);
        out["warranty"] = clean.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(clean);
    }
    if (in["report_symptoms"].isString()) out["report_symptoms"] = in["report_symptoms"].toString().left(4000);
    return out;
}

struct Checked {
    QJsonObject profiles, stability, preferences;
    QStringList warnings;
    QJsonValue device, exported;
};

// Validate a backup into cleaned parts and warnings. Throws Failure if it isn't one.
static Checked check(const QJsonValue &data) {
    if (!data.isObject() || data.toObject()["format"].toString() != FORMAT || !data.toObject()["format"].isString())
        throw Failure{QStringLiteral("this isn't a CoolPilot backup file")};
    const QJsonObject o = data.toObject();
    qint64 version = 0;
    if (!py::wholeNumber(o["version"], &version) || version > VERSION)
        throw Failure{QStringLiteral("this backup was made by a newer CoolPilot - update CoolPilot first")};
    Checked c;
    auto part = [&](const char *key) { return py::truthy(o[QLatin1String(key)]) ? o[QLatin1String(key)] : QJsonValue(QJsonObject()); };
    c.profiles = checkedProfiles(part("profiles"), c.warnings);
    c.stability = checkedStability(part("stability"), c.warnings);
    c.preferences = checkedPreferences(part("preferences"), c.warnings);
    const QString dev = py::truthy(o["device"]) ? py::str(o["device"]).left(80) : QString();
    c.device = dev.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(dev);
    c.exported = o["exported"].isDouble() ? o["exported"] : QJsonValue(QJsonValue::Null);
    return c;
}

QJsonObject inspect(const QJsonValue &data) {
    const Checked c = check(data);
    QStringList names = c.profiles.keys();
    names.sort();
    QStringList prefs = c.preferences.keys();
    prefs.sort();
    return {{"device", c.device}, {"exported", c.exported}, {"this_device", device::name()}, {"profiles", QJsonArray::fromStringList(names)},
            {"stability_items", c.stability["items"].toObject().size()},
            {"stability_on", c.preferences.contains(QStringLiteral("stability_on")) ? c.preferences["stability_on"] : QJsonValue(QJsonValue::Null)},
            {"preferences", QJsonArray::fromStringList(prefs)}, {"warnings", QJsonArray::fromStringList(c.warnings)}};
}

static void merge(QJsonObject &into, const QJsonObject &from) {
    for (auto it = from.begin(); it != from.end(); ++it) into[it.key()] = it.value();
}

QJsonObject restore(const QJsonValue &data, const QJsonArray &requested) {
    QStringList parts;
    QStringList ordered;
    for (const QJsonValue &r : requested)
        if (r.isString() && PARTS.contains(r.toString())) ordered << r.toString();
    parts = ordered;
    if (parts.isEmpty()) throw Failure{QStringLiteral("choose what to restore")};
    Checked c = check(data);
    QJsonObject results;
    const QJsonObject pref = parts.contains(QStringLiteral("preferences")) ? c.preferences : QJsonObject();
    const bool touchesModes = parts.contains(QStringLiteral("stability")) || parts.contains(QStringLiteral("preferences"));

    // hand the hardware back cleanly first, so Stability restores what it changed
    const bool wasOn = stability::isOn();
    if (wasOn && touchesModes) merge(results, stability::turnOff());

    if (parts.contains(QStringLiteral("profiles"))) {
        QJsonObject mine = profiles::userProfiles();
        merge(mine, c.profiles);
        config::save(QStringLiteral("profiles.json"), mine);
    }
    if (parts.contains(QStringLiteral("stability"))) config::save(stability::FILE, c.stability);
    if (!pref.isEmpty()) {
        QJsonObject keep;
        for (auto it = pref.begin(); it != pref.end(); ++it)
            if (it.key() != QLatin1String("stability_on") && it.key() != QLatin1String("active_profile") && it.key() != QLatin1String("boot_profile") && it.key() != QLatin1String("nightlight"))
                keep.insert(it.key(), it.value());
        for (const char *k : {"boot_profile", "active_profile"}) {
            const QString name = pref[QLatin1String(k)].toString();
            if (!name.isEmpty() && !profiles::get(name)) {
                QString label = QLatin1String(k);
                label.replace(QLatin1Char('_'), QLatin1Char(' '));
                c.warnings << QStringLiteral("%1 “%2” isn't on this laptop - left unset").arg(label, name);
            } else {
                keep.insert(QLatin1String(k), pref.contains(QLatin1String(k)) ? pref[QLatin1String(k)] : QJsonValue(QJsonValue::Null));
            }
        }
        if (!keep.isEmpty()) config::update(keep);
        if (pref.contains(QStringLiteral("charge_limit_boot"))) merge(results, chargeLimit::enforceBootLimit());  // before Stability mode notes what to go back to
        if (pref.contains(QStringLiteral("keyboard_rgb"))) merge(results, keyboard::enforce());
        if (pref.contains(QStringLiteral("nightlight"))) merge(results, nightLight::restore(pref["nightlight"].toObject()));
    }

    // put the laptop into the state the backup describes
    if (touchesModes) {
        const bool wantOn = !pref.isEmpty() && pref.contains(QStringLiteral("stability_on")) ? pref["stability_on"].toBool() : wasOn;
        const QString name = pref.isEmpty() ? QString() : pref["active_profile"].toString();
        if (wantOn) merge(results, stability::turnOn());
        else if (!name.isEmpty() && name != QLatin1String("Stability") && profiles::get(name)) merge(results, profiles::apply(name));
        else merge(results, fanMode::enforce());
    }
    return {{"restored", QJsonArray::fromStringList(parts)}, {"warnings", QJsonArray::fromStringList(c.warnings)}, {"results", results}};
}

}  // namespace backup
