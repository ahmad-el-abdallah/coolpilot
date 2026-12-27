#pragma once
// The Displays page: arrange, duplicate or switch off monitors, the way Windows' display settings work (a port of backend/coolpilot/desktop/monitors.py).
// What a desktop needs is in displaybackends.h and its backends; the arithmetic is displaylayout.h. This puts them together and adds what Windows does
// around them: a change is undone after 15 seconds unless it is kept (by a timer here: the page may be on the screen that went dark), every set of
// connected monitors has its own remembered arrangement, and if the only display that was on is unplugged the others are switched on.
#include <QJsonObject>
#include <QJsonValue>
#include <QString>

namespace monitors {

QJsonObject describe();
// `layout` is what the page sent: a list of {name, ...}. Throws Failure.
QJsonObject arrange(const QJsonValue &layout, bool confirm);
// extend | duplicate | only (with the display's name, or "internal" / "external"). Throws Failure.
QJsonObject project(const QString &mode, const QJsonValue &name, bool confirm);
QJsonObject keep();     // throws Failure
QJsonObject revert();   // throws Failure
// Put back the arrangement remembered for the monitors connected now; true if anything was changed. Throws Failure.
bool restore(bool rescueOnly = false);
// Looks at the connectors and the desktops' sockets every `everySeconds` and calls restore() when they changed and settled
void startWatcher(double everySeconds);

}  // namespace monitors
