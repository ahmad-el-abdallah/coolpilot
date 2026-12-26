// The words of `coolpilot status` and `coolpilot bar` (describe() and bar_json() in backend/coolpilot/cli.py), shared by
// coolpilot-bar and the coolpilot command (cli/). Keep them in step with cli.py until the Python one goes.
#pragma once
#include <QJsonObject>
#include <QString>
#include <QStringList>

namespace statustext {

QStringList describe(const QJsonObject &status);
// The one-line JSON for a status bar; with a null status, the "not running" form carrying `error`
QJsonObject barJson(const QJsonObject *status, const QString &error);
// Python's truthiness of a JSON value
bool truthy(const QJsonValue &v);
// "51°C", or a dash when the value is not a number
QString temp(const QJsonValue &v);
// The name a performance mode goes by ("quiet" -> "Silent")
QString modeName(const QString &profile);

}  // namespace statustext
