#pragma once
// The black box: an always-on, low-rate recorder of what the laptop is doing, kept in SQLite (the same file the Python service wrote).
#include <QJsonObject>
#include <QString>

namespace blackbox {

void configure(const QString &dataDir, double intervalSeconds);
// Open the history, clear the clean-shutdown marker, catch up, and start recording every interval
void start();
// Called when the service is told to stop (the init system's SIGTERM): this boot ended cleanly
void markCleanShutdown();
QJsonObject status();

}  // namespace blackbox
