#include "tuning.h"

#include "config.h"
#include "hardware.h"
#include "pyformat.h"
#include "settings.h"
#include "sysfs.h"

// Stability mode: a set of protections against the freeze/reset fault (less heat and current = less stress on weak solder joints).
// The choices are kept in stability.json, which holds only what the user changed; the rest falls back to RECOMMENDED. While Stability is on,
// changes apply immediately, and an item that gets switched off goes back to its value from before Stability was turned on.
namespace stability {

const QString FILE = QStringLiteral("stability.json");

struct Item {
    QString key;
    QJsonValue recommended;
};
// the order is the order of the page
static const QList<Item> &recommended() {
    static const QList<Item> r{{"platform_profile", "quiet"}, {"cpu_boost", false}, {"cpu_max_mhz", 3000}, {"epp", "power"}, {"ppt_pl1", 35},
                               {"ppt_pl2", 45}, {"ppt_pl3", 45}, {"gpu_dynamic_boost", profiles::MIN}, {"gpu_temp_target", profiles::MIN}, {"charge_limit", 80}};
    return r;
}
// settings whose allowed range changes between charger and battery: stored values may be outside today's range (clamped when applied) or MIN
static const QStringList POWER_DEPENDENT{"ppt_pl1", "ppt_pl2", "ppt_pl3", "gpu_dynamic_boost", "gpu_temp_target"};
static const QStringList SECTION_ORDER{"heat", "cpu", "limits", "gpu", "battery"};
static QStringList sectionKeys(const QString &id) {
    if (id == QLatin1String("heat")) return {"platform_profile"};
    if (id == QLatin1String("cpu")) return {"cpu_boost", "cpu_max_mhz", "epp"};
    if (id == QLatin1String("limits")) return {"ppt_pl1", "ppt_pl2", "ppt_pl3"};
    if (id == QLatin1String("gpu")) return {"gpu_dynamic_boost", "gpu_temp_target"};
    if (id == QLatin1String("battery")) return {"charge_limit"};
    return {};
}
static bool isKey(const QString &key) {
    for (const Item &i : recommended())
        if (i.key == key) return true;
    return false;
}
static QJsonObject fansRecommended() { return {{"enabled", true}, {"preset", "stability"}}; }

QJsonObject storedConfig() { return config::load(FILE, QJsonObject()).toObject(); }

bool isOn() {
    const QJsonObject cfg = config::get();
    // installs from before the Stability page only recorded it as the active profile
    if (cfg.contains(QStringLiteral("stability_on"))) return py::truthy(cfg["stability_on"]);
    return cfg["active_profile"].toString() == QLatin1String("Stability");
}

// recommended values overlaid with the user's changes
QJsonObject settingsConfig() {
    const QJsonObject stored = storedConfig();
    const QJsonObject userItems = stored["items"].toObject();
    QJsonObject items;
    for (const Item &i : recommended()) {
        const QJsonObject user = userItems[i.key].toObject();
        items[i.key] = QJsonObject{{"enabled", user.contains(QStringLiteral("enabled")) ? user["enabled"] : QJsonValue(true)},
                                   {"value", user.contains(QStringLiteral("value")) ? user["value"] : i.recommended}};
    }
    QJsonObject fan = fansRecommended();
    const QJsonObject userFans = stored["fans"].toObject();
    for (auto it = userFans.begin(); it != userFans.end(); ++it) fan[it.key()] = it.value();
    return {{"items", items}, {"fans", fan}};
}

static QJsonObject fanSpec(const QString &preset) {
    QJsonObject o;
    for (int n : {1, 2}) o.insert(QString::number(n), QJsonObject{{"custom", true}, {"points", fans::presetsObject()[preset]}});
    return o;
}

QJsonObject profile() {
    const QJsonObject cfg = settingsConfig();
    QJsonObject settingsOut;
    for (const Item &i : recommended()) {
        const QJsonObject item = cfg["items"].toObject()[i.key].toObject();
        if (item["enabled"].toBool()) settingsOut.insert(i.key, item["value"]);
    }
    QJsonObject prof{{"description", "Cool and steady: low power, no boost. Helps laptops that freeze or reset under load."}, {"settings", settingsOut}};
    const QJsonObject fan = cfg["fans"].toObject();
    if (fan["enabled"].toBool() && fans::available()) prof["fans"] = fanSpec(fan["preset"].toString());
    return prof;
}

// --------------------------------------------------------------------------- //

static void snapshotBefore() {
    QJsonObject snap{{"settings", settings::snapshot()}};
    if (fans::available()) {
        QJsonObject f;
        for (const QJsonValue &v : fans::readAll()["fans"].toArray()) {
            const QJsonObject o = v.toObject();
            f.insert(QString::number(o["fan"].toInt()), QJsonObject{{"custom", o["custom"]}, {"points", o["points"]}});
        }
        snap["fans"] = f;
    }
    QJsonObject profs = profiles::userProfiles();
    profs[profiles::BEFORE_STABILITY] = snap;
    config::save(QStringLiteral("profiles.json"), profs);
}

static std::optional<QJsonObject> before() {
    const QJsonObject profs = profiles::userProfiles();
    return profs.contains(profiles::BEFORE_STABILITY) ? std::optional<QJsonObject>(profs[profiles::BEFORE_STABILITY].toObject()) : std::nullopt;
}

static void merge(QJsonObject &into, const QJsonObject &from) {
    for (auto it = from.begin(); it != from.end(); ++it) into[it.key()] = it.value();
}

QJsonObject turnOn() {
    if (!isOn()) snapshotBefore();  // remember what to restore when it's turned off
    const QJsonObject prof = profile();
    QJsonObject results = profiles::applySettings(prof["settings"].toObject());
    config::update({{"stability_on", true}, {"active_profile", "Stability"}});
    merge(results, fanMode::enforce());  // Stability's fan option, or the Fans page mode
    return results;
}

static QJsonObject restore(const QStringList &keys) {
    const auto prev = before();
    if (!prev) return {};
    QJsonObject want;
    const QJsonObject was = (*prev)["settings"].toObject();
    for (const QString &k : keys)
        if (was.contains(k)) want.insert(k, was[k]);
    return profiles::applySettings(want);
}

QJsonObject turnOff() {
    const QJsonObject items = settingsConfig()["items"].toObject();
    QStringList keys;
    for (const Item &i : recommended())
        if (items[i.key].toObject()["enabled"].toBool()) keys << i.key;
    QJsonObject results;
    if (before()) {
        results = restore(keys);
    } else {
        QJsonObject want;
        const QJsonObject balanced = profiles::builtinSettings(QStringLiteral("Balanced"));
        for (const QString &k : keys)
            if (balanced.contains(k)) want.insert(k, balanced[k]);
        results = profiles::applySettings(want);
    }
    config::update({{"stability_on", false}, {"active_profile", QJsonValue::Null}});
    merge(results, fanMode::enforce());  // back to the Fans page mode
    return results;
}

// --------------------------------------------------------------------------- //

static QJsonValue validateValue(const QString &key, const QJsonValue &value) {
    const Setting *s = settings::find(key);
    if (POWER_DEPENDENT.contains(key)) {
        if (value.isString() && value.toString() == profiles::MIN) return profiles::MIN;
        qint64 n = 0;
        if (py::wholeNumber(value, &n) && n >= 0 && n <= 250) return value;  // fitted into the live firmware range when applied
        throw Failure{QStringLiteral("%1: expected watts/°C or 'lowest allowed'").arg(s->label)};
    }
    try {
        return s->validate(value);
    } catch (const SettingError &e) {
        throw Failure{e.message};
    }
}

// While on: restore items that were just switched off, then re-apply.
static QJsonObject afterChange(const QJsonObject &was) {
    if (!isOn()) return {};
    const QJsonObject after = settingsConfig();
    QStringList off;
    for (const Item &i : recommended())
        if (was["items"].toObject()[i.key].toObject()["enabled"].toBool() && !after["items"].toObject()[i.key].toObject()["enabled"].toBool()) off << i.key;
    QJsonObject results = restore(off);
    merge(results, turnOn());  // also puts the right fans back
    return results;
}

QJsonObject update(const QJsonObject &items, const QJsonObject &fanPatch) {
    const QJsonObject was = settingsConfig();
    QJsonObject stored = storedConfig();
    for (auto it = items.begin(); it != items.end(); ++it) {
        if (!isKey(it.key())) throw Failure{QStringLiteral("'%1' is not part of Stability mode").arg(it.key())};
        if (!it.value().isObject()) throw Failure{QStringLiteral("each item must be an object")};
        const QJsonObject patch = it.value().toObject();
        QJsonObject all = stored["items"].toObject();
        QJsonObject entry = all[it.key()].toObject();
        if (patch.contains(QStringLiteral("enabled"))) {
            if (!patch["enabled"].isBool()) throw Failure{QStringLiteral("enabled must be true/false")};
            entry["enabled"] = patch["enabled"];
        }
        if (patch.contains(QStringLiteral("value"))) entry["value"] = validateValue(it.key(), patch["value"]);
        all[it.key()] = entry;
        stored["items"] = all;
    }
    if (!fanPatch.isEmpty()) {
        QJsonObject entry = stored["fans"].toObject();
        if (fanPatch.contains(QStringLiteral("enabled"))) {
            if (!fanPatch["enabled"].isBool()) throw Failure{QStringLiteral("enabled must be true/false")};
            entry["enabled"] = fanPatch["enabled"];
        }
        if (fanPatch.contains(QStringLiteral("preset"))) {
            if (!fanPatch["preset"].isString() || !fans::presetsObject().contains(fanPatch["preset"].toString()))
                throw Failure{QStringLiteral("unknown fan preset '%1'").arg(py::str(fanPatch["preset"]))};
            entry["preset"] = fanPatch["preset"];
        }
        stored["fans"] = entry;
    }
    config::save(FILE, stored);
    return afterChange(was);
}

// Back to recommended: one item, the fans ("fans"), or everything.
QJsonObject reset(const std::optional<QString> &key) {
    const QJsonObject was = settingsConfig();
    QJsonObject stored = storedConfig();
    if (!key) {
        stored = {};
    } else if (*key == QLatin1String("fans")) {
        stored.remove(QStringLiteral("fans"));
    } else if (isKey(*key)) {
        QJsonObject items = stored["items"].toObject();
        items.remove(*key);
        if (stored.contains(QStringLiteral("items"))) stored["items"] = items;
    } else {
        throw Failure{QStringLiteral("'%1' is not part of Stability mode").arg(*key)};
    }
    config::save(FILE, stored);
    return afterChange(was);
}

// Switch a whole page section: "default" leaves it out of Stability mode and puts its factory (first-boot) values back right away;
// "stability" includes it in Stability mode (applied now if Stability mode is on).
QJsonObject setSection(const QString &section, const QString &mode) {
    if (mode != QLatin1String("default") && mode != QLatin1String("stability")) throw Failure{QStringLiteral("mode must be 'default' or 'stability'")};
    if (section != QLatin1String("fans") && !SECTION_ORDER.contains(section)) throw Failure{QStringLiteral("unknown section '%1'").arg(section)};
    const bool include = mode == QLatin1String("stability");
    QJsonObject stored = storedConfig();
    QJsonObject results;
    if (section == QLatin1String("fans")) {
        QJsonObject f = stored["fans"].toObject();
        f["enabled"] = include;
        stored["fans"] = f;
        config::save(FILE, stored);
        if (!include) {
            config::update({{"fan_mode", "default"}, {"fan_custom", QJsonValue::Null}});  // factory automatic fans
            merge(results, fanMode::enforce());
        } else if (isOn()) {
            merge(results, fanMode::enforce());
        }
        return results;
    }
    const QStringList keys = sectionKeys(section);
    QJsonObject items = stored["items"].toObject();
    for (const QString &k : keys) {
        QJsonObject e = items[k].toObject();
        e["enabled"] = include;
        items[k] = e;
    }
    stored["items"] = items;
    config::save(FILE, stored);
    if (!include) {
        QJsonObject defaults;
        for (const QString &k : keys)
            if (settings::find(k)->available()) defaults.insert(k, profiles::DEFAULT);
        merge(results, profiles::applySettings(defaults));
    }
    if (isOn()) merge(results, turnOn());  // re-apply the included sections too: a performance-mode change makes the firmware reload its power limits
    return results;
}

void setBoot(bool enabled) {
    if (enabled) profiles::setBoot(QStringLiteral("Stability"));
    else if (config::get()["boot_profile"].toString() == QLatin1String("Stability")) profiles::setBoot(std::nullopt);
}

static QString sectionMode(const QStringList &keys, const QJsonObject &cfg) {
    QList<bool> enabled;
    for (const QString &k : keys)
        if (settings::find(k)->available()) enabled << cfg["items"].toObject()[k].toObject()["enabled"].toBool();
    if (enabled.isEmpty()) return QStringLiteral("unsupported");
    const bool all = !enabled.contains(false), none = !enabled.contains(true);
    return all ? QStringLiteral("stability") : none ? QStringLiteral("default") : QStringLiteral("mixed");
}

// status for the page
QJsonObject state() {
    const QJsonObject cfg = settingsConfig();
    const bool on = isOn();
    const auto prev = on ? before() : std::nullopt;
    QJsonArray items;
    int enabledCount = 0, totalCount = 0;
    for (const Item &rec : recommended()) {
        const Setting *s = settings::find(rec.key);
        const QJsonObject d = s->describe();
        const QJsonObject item = cfg["items"].toObject()[rec.key].toObject();
        QJsonValue target, note, skip;
        if (d["available"].toBool()) {
            try {
                const auto r = profiles::resolve(rec.key, item["value"]);
                target = r.first;
                QString n = r.second;
                while (n.startsWith(QLatin1Char(':')) || n.startsWith(QLatin1Char(' '))) n.remove(0, 1);
                if (!n.isEmpty()) note = n;
            } catch (const profiles::Skip &e) {
                skip = e.why;
            }
        }
        QJsonValue status;
        if (!d["available"].toBool()) status = QStringLiteral("unsupported");
        else if (!on) status = QJsonValue::Null;
        else if (!item["enabled"].toBool()) status = QStringLiteral("off");
        else if (skip.isString()) status = QStringLiteral("firmware");
        else status = d["value"] == target ? QStringLiteral("applied") : QStringLiteral("different");
        const bool enabled = item["enabled"].toBool();
        const bool customized = !(item["enabled"].isBool() && enabled) || item["value"] != rec.recommended;
        QJsonValue restoreValue;
        if (prev && enabled) restoreValue = (*prev)["settings"].toObject().value(rec.key);
        items.append(QJsonObject{{"key", rec.key}, {"enabled", item["enabled"]}, {"value", item["value"]}, {"recommended", rec.recommended},
                                 {"customized", customized}, {"target", target.isUndefined() ? QJsonValue(QJsonValue::Null) : target},
                                 {"note", note.isUndefined() ? QJsonValue(QJsonValue::Null) : note}, {"skip", skip.isUndefined() ? QJsonValue(QJsonValue::Null) : skip},
                                 {"status", status}, {"restore", restoreValue.isUndefined() ? QJsonValue(QJsonValue::Null) : restoreValue}, {"setting", d}});
        if (enabled && d["available"].toBool()) ++enabledCount;
        if (d["available"].toBool()) ++totalCount;
    }
    const QJsonObject fan = cfg["fans"].toObject();
    QJsonValue fanStatus;
    if (on && fan["enabled"].toBool() && fans::available()) {
        const QJsonArray want = fans::presetsObject()[fan["preset"].toString()].toArray();
        bool ok = true;
        for (const QJsonValue &f : fans::readAll()["fans"].toArray())
            ok = ok && f.toObject()["custom"].toBool() && f.toObject()["points"].toArray() == want;
        fanStatus = ok ? QStringLiteral("applied") : QStringLiteral("different");
    }
    QJsonArray sections;
    for (const QString &id : SECTION_ORDER)
        sections.append(QJsonObject{{"id", id}, {"keys", QJsonArray::fromStringList(sectionKeys(id))}, {"mode", sectionMode(sectionKeys(id), cfg)}});
    QJsonObject fansOut = fan;
    fansOut["recommended"] = fansRecommended();
    fansOut["presets"] = fans::presetsObject();
    fansOut["available"] = fans::available();
    fansOut["status"] = fanStatus.isUndefined() ? QJsonValue(QJsonValue::Null) : fanStatus;
    return {{"on", on}, {"sections", sections}, {"boot", config::get()["boot_profile"].toString() == QLatin1String("Stability")},
            {"power_source", profiles::powerSource()}, {"items", items}, {"fans", fansOut},
            {"enabled_count", enabledCount + (fan["enabled"].toBool() ? 1 : 0)}, {"total_count", totalCount + (fans::available() ? 1 : 0)}};
}

}  // namespace stability
