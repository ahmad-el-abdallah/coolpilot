#pragma once
// The user's desktop, as far as the service needs to find it. (Talking to it, the night light itself, displays: phase 2e.)
#include <QJsonObject>
#include <QList>
#include <QPair>
#include <QString>
#include <optional>

namespace session {

void setRunUser(const QString &dir);
// (user id, runtime dir) of every logged-in user with a session bus; as root every real user, otherwise only whoever runs this
QList<QPair<uint, QString>> sessions();
// (user id, runtime dir) of the first logged-in user running Hyprland
std::optional<QPair<uint, QString>> findHyprland();

}  // namespace session

namespace nightLight {
// A saved night light setup (from a backup) checked and filled in, or Failure
QJsonObject checkSaved(const QJsonValue &saved);
// Save it, and switch to it when there is a desktop to switch
QJsonObject restore(const QJsonObject &cfg);
}  // namespace nightLight

namespace alerts {
QJsonObject state();
QJsonObject normalize(const QJsonObject &body);   // throws Failure
QJsonObject update(const QJsonObject &body);      // throws Failure
void clearRecent();
bool isKind(const QString &kind);
}  // namespace alerts

namespace device {
QString name();      // "ASUS TUF Gaming A15 FA507NVR"
QString cpuModel();
}  // namespace device
