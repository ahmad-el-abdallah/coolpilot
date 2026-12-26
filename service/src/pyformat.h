#pragma once
// Words the way the Python service wrote them: the tests and the window match on these messages.
#include <QJsonValue>
#include <QString>
#include <QStringList>

namespace py {

// 'text' as Python's repr() writes a str
QString repr(const QString &s);
// ['a', 'b']
QString repr(const QStringList &list);
// str(value) of a JSON value, as Python prints it (True, None, 5, 2.5, text)
QString str(const QJsonValue &v);
// bool(value) of a JSON value
bool truthy(const QJsonValue &v);
// round(x, digits) for the readings
double round(double x, int digits);
// A whole number as Python's int(): false if it is not one (bool, text, a fraction)
bool wholeNumber(const QJsonValue &v, qint64 *out);

}  // namespace py
