#pragma once
// Profiles: named sets of settings, the built-in ones and the user's, and what is put back at boot.
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>

#include <optional>
#include <utility>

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
