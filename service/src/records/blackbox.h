#pragma once
// The black box: an always-on, low-rate recorder of what the laptop is doing, kept in SQLite (the same file the Python service wrote).
#include <QJsonArray>
#include <QJsonObject>
#include <QString>

#include <optional>

namespace blackbox {

void configure(const QString &dataDir, double intervalSeconds);
// Open the history, clear the clean-shutdown marker, catch up, and start recording every interval
void start();
// Called when the service is told to stop (the init system's SIGTERM): this boot ended cleanly
void markCleanShutdown();
QJsonObject status();
// The recorder's newest reading, {} before the first
QJsonObject lastSample();
// Sessions from the black box's own data, newest first (what crashdiag::crashHistory uses with no journal)
QJsonArray bootsFromSamples(int limit);
// Crash sessions newest first, with the black box's last readings where recorded
QJsonArray crashEvents(int limit = 60);
std::optional<QJsonObject> crashDetail(const QString &boot);
// The History page's points for one of 6h 24h 7d 30d 90d; throws Failure for another range
QJsonObject history(const QString &range);

}  // namespace blackbox
