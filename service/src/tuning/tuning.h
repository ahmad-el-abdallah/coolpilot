#pragma once
// What the user chose and what is put back: profiles, Stability mode, the fan mode that sticks, the charge limit.
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>
#include <optional>

// A refusal with words for the person: the API answers it with a 400 (or the 404 the call says).
struct Failure {
    QString message;
};

namespace profiles {

extern const QString DEFAULT;  // "__default__": the firmware's own value
extern const QString MIN;      // "__min__": the lowest the firmware allows right now
extern const QString MAX;
extern const QString BEFORE_STABILITY;

// Nothing should be written for this setting right now (the reason is the message)
struct Skip {
    QString why;
};

bool isBuiltin(const QString &name);
QJsonObject userProfiles();     // everything in profiles.json, with what CoolPilot keeps there for itself (names that start with _)
QJsonObject visibleProfiles();  // only the profiles the user made
QJsonArray list();
std::optional<QJsonObject> get(const QString &name);
void saveCurrent(const QString &name, const QString &description, bool includeFans);  // throws Failure
void remove(const QString &name);                                                     // throws Failure
void setBoot(const std::optional<QString> &name);                                     // throws Failure
std::pair<QJsonValue, QString> resolve(const QString &key, const QJsonValue &value);  // throws Skip
QJsonObject applySettings(const QJsonObject &settings);
QJsonObject applyFans(const QJsonValue &spec);
QJsonObject apply(const QString &name);                                               // throws Failure("no such profile")
QJsonObject applyBoot(bool reapply);
QJsonObject factoryReset(bool deleteProfiles);
QJsonObject builtinSettings(const QString &name);
bool isOk(const QString &result);
QString powerSource();
void setPlatformProfile(const QString &value);

}  // namespace profiles

namespace fanMode {
bool isMode(const QJsonValue &v);
QString mode();
QJsonObject enforce();                          // put the chosen fan mode back (the firmware just reloaded its own curves)
QJsonObject setMode(const QString &mode);       // throws Failure
QJsonObject state();
void rememberCustom();
}  // namespace fanMode

namespace chargeLimit {
std::optional<QJsonObject> fullOnceActive();
QJsonObject fullOnceState();
QJsonObject startFullOnce();                    // throws Failure, SettingError
QJsonObject stopFullOnce(const QString &reason = QStringLiteral("cancelled"), bool restore = true);
QJsonObject enforceBootLimit();
QString tick();                                 // "full", "timeout" or ""
void startWatcher(double everySeconds);
}  // namespace chargeLimit

namespace stability {
extern const QString FILE;
bool isOn();
bool isKey(const QString &key);                 // a setting that Stability mode manages
QJsonObject settingsConfig();
QJsonObject profile();
QJsonObject storedConfig();
QJsonObject turnOn();
QJsonObject turnOff();
QJsonObject update(const QJsonObject &items, const QJsonObject &fans);               // throws Failure
QJsonObject reset(const std::optional<QString> &key);                                // throws Failure
QJsonObject setSection(const QString &section, const QString &mode);                 // throws Failure
void setBoot(bool enabled);
QJsonObject state();
}  // namespace stability

namespace backup {
QJsonObject exportAll();
QJsonObject inspect(const QJsonValue &data);                               // throws Failure
QJsonObject restore(const QJsonValue &data, const QJsonArray &parts);      // throws Failure
}  // namespace backup
