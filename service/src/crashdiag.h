#pragma once
// Crash history (which sessions ended in a freeze or reset) and the crash tests run from the window.
#include <QJsonArray>
#include <QJsonObject>

namespace crashdiag {

// Sessions newest first: {index, boot_id, start, end, ending: running|clean|crash|unknown, minutes}.
// With a journal (journalctl on the PATH) it decides; without one the black box's own clean-shutdown markers do.
QJsonArray crashHistory(int limit = 30);

}  // namespace crashdiag
