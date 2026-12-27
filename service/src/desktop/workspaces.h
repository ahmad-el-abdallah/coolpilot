#pragma once
// Hyprland's workspaces: the ten fixed slots, the windows in them, switching and moving.
#include <QJsonObject>
#include <QString>

namespace workspaces {
// The ten fixed slots with their windows; {"available": false, "workspaces": []} without a Hyprland session
QJsonObject describe();
QJsonObject switchTo(qint64 workspace);                                       // throws Failure
QJsonObject move(const QString &address, qint64 workspace, bool follow);      // throws Failure
}  // namespace workspaces
