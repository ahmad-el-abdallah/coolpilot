#pragma once
// Night light: hyprsunset's settings file and the daemon itself.
#include <QJsonObject>
#include <QJsonValue>
#include <QString>

namespace nightLight {
// A saved night light setup (from a backup) checked and filled in, or Failure
QJsonObject checkSaved(const QJsonValue &saved);
// Save it, and switch to it when there is a desktop to switch
QJsonObject restore(const QJsonObject &cfg);
QJsonObject describe();
// Switch to `mode` with the values of `over` that are set (a null counts as not set); throws Failure
QJsonObject setMode(const QString &mode, const QJsonObject &over, bool save = true);
// At boot and after sleep: put the saved setup back (nothing when it is off)
QJsonObject enforce();
}  // namespace nightLight
