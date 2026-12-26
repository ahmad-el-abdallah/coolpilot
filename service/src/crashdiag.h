#pragma once
// Crash history (which sessions ended in a freeze or reset) and the crash tests run from the window.
#include <QJsonArray>
#include <QJsonObject>
#include <QStringList>

namespace crashdiag {

// Sessions newest first: {index, boot_id, start, end, ending: running|clean|crash|unknown, minutes}.
// With a journal (journalctl on the PATH) it decides; without one the black box's own clean-shutdown markers do.
QJsonArray crashHistory(int limit = 30);

// Where ~/crashdiag is (COOLPILOT_DIAG_DIR, else the user's home) and who the tests run as
void configure(const QString &diagDir, const QString &user, uint uid, const QString &home);
bool available();
QJsonObject status();
QJsonObject start(const QString &test, qint64 minutes);   // throws Failure
QJsonObject mark(const QString &area);                    // throws Failure
QJsonObject stop();
QJsonArray logs();
QJsonObject readLog(const QString &name, int tail = 200);  // throws Failure
QJsonArray results();
QString report();                                          // throws Failure
QStringList testNames();

}  // namespace crashdiag
