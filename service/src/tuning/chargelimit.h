#pragma once
// The battery charge limit, and charging to 100% once.
#include <QJsonObject>
#include <QString>

#include <optional>

namespace chargeLimit {
std::optional<QJsonObject> fullOnceActive();
QJsonObject fullOnceState();
QJsonObject startFullOnce();                    // throws Failure, SettingError
QJsonObject stopFullOnce(const QString &reason = QStringLiteral("cancelled"), bool restore = true);
QJsonObject enforceBootLimit();
QString tick();                                 // "full", "timeout" or ""
void startWatcher(double everySeconds);
}  // namespace chargeLimit
