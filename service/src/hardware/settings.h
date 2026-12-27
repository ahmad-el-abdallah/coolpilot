#pragma once
// Whitelisted sysfs settings: the only things the service writes. Each is described once; writes are
// checked against its type and the firmware's live range. Nothing accepts a raw path.
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>

#include <functional>
#include <optional>
#include <vector>

struct SettingError {
    QString message;
};

struct Setting {
    QString key, label, group, kind;  // kind: "choice" | "int" | "bool"
    QString unit, help;
    QStringList keywords;
    std::function<QStringList()> paths;
    std::function<QStringList()> choices;                 // choice only
    std::function<std::optional<qint64>()> min, max;      // int only
    std::function<QJsonValue()> defaultValue;
    int factor = 1;                                       // value * factor = what the file holds (MHz to kHz)
    bool hasFromRaw = false;
    std::function<QJsonValue(const QString &)> fromRaw;
    std::function<bool(const QString &)> inverted;        // bool files where 1 means "off"

    bool available() const;
    QJsonValue get() const;
    QJsonObject describe() const;
    QJsonValue validate(const QJsonValue &value) const;   // throws SettingError
    void set(const QJsonValue &value) const;              // throws SettingError
};

namespace settings {

const std::vector<Setting> &all();
const Setting *find(const QString &key);
QJsonArray describeAll();
QJsonObject snapshot();   // the value of every available setting (to save a profile)
// Validates and writes; returns the setting as it is now. Throws SettingError.
QJsonObject set(const QString &key, const QJsonValue &value);

}  // namespace settings
