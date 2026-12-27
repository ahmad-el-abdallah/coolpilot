#pragma once
// CoolPilot's saved JSON files, in COOLPILOT_CONFIG_DIR (default /etc/coolpilot). Every write replaces the file in one step.
#include <QJsonObject>
#include <QJsonValue>
#include <QString>

namespace config {

void setDir(const QString &dir);
QString path(const QString &name);
QJsonValue load(const QString &name, const QJsonValue &fallback);
bool save(const QString &name, const QJsonValue &data);
QJsonObject get();                                   // config.json
QJsonObject update(const QJsonObject &changes);      // merge into config.json; a null value is written as null

}  // namespace config
