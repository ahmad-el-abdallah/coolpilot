#pragma once
// Values and errors in the words Python uses for them. The first version of the service was written in Python, and the messages,
// the saved files and the tests kept its wording.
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
// repr(float) as Python writes it: the shortest text that reads back the same (0.5, -0.3, 1.0)
QString floatRepr(double d);
// float(value) of a JSON value (a number, true, or text that reads as one; anything else is Python's error)
bool floatFromValue(const QJsonValue &v, double *out, QString *error);
// bool(value) of a JSON value
bool truthy(const QJsonValue &v);
// round(x, digits) for the readings
double round(double x, int digits);
// A whole number as Python's int(): false if it is not one (bool, text, a fraction)
bool wholeNumber(const QJsonValue &v, qint64 *out);

// int(text): the number, or false with Python's words for why not in `error`
bool intFromText(const QString &text, qint64 *out, QString *error);
// int(value) of a JSON value (a number is cut to whole, true is 1, text is read, anything else is Python's TypeError)
bool intFromValue(const QJsonValue &v, qint64 *out, QString *error);

}  // namespace py
