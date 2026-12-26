#include "pyformat.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <cmath>

namespace py {

QString repr(const QString &s) {
    const bool single = s.contains(QLatin1Char('\'')) && !s.contains(QLatin1Char('"'));
    const QChar q = single ? QLatin1Char('"') : QLatin1Char('\'');
    QString out(q);
    for (const QChar c : s) {
        if (c == QLatin1Char('\\')) out += QStringLiteral("\\\\");
        else if (c == q) out += QString(QLatin1Char('\\')) + c;
        else if (c == QLatin1Char('\n')) out += QStringLiteral("\\n");
        else out += c;
    }
    return out + q;
}

QString repr(const QStringList &list) {
    QStringList parts;
    for (const QString &s : list) parts << repr(s);
    return QLatin1Char('[') + parts.join(QStringLiteral(", ")) + QLatin1Char(']');
}

QString str(const QJsonValue &v) {
    switch (v.type()) {
    case QJsonValue::Null:
    case QJsonValue::Undefined: return QStringLiteral("None");
    case QJsonValue::Bool: return v.toBool() ? QStringLiteral("True") : QStringLiteral("False");
    case QJsonValue::Double: {
        const double d = v.toDouble();
        if (d == std::floor(d) && std::fabs(d) < 1e15) return QString::number(static_cast<qint64>(d));
        return QString::number(d, 'g', 17);
    }
    case QJsonValue::String: return v.toString();
    case QJsonValue::Array: return QString::fromUtf8(QJsonDocument(v.toArray()).toJson(QJsonDocument::Compact));
    case QJsonValue::Object: return QString::fromUtf8(QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact));
    }
    return {};
}

bool truthy(const QJsonValue &v) {
    switch (v.type()) {
    case QJsonValue::Null:
    case QJsonValue::Undefined: return false;
    case QJsonValue::Bool: return v.toBool();
    case QJsonValue::Double: return v.toDouble() != 0.0;
    case QJsonValue::String: return !v.toString().isEmpty();
    case QJsonValue::Array: return !v.toArray().isEmpty();
    case QJsonValue::Object: return !v.toObject().isEmpty();
    }
    return false;
}

double round(double x, int digits) {
    const double f = std::pow(10.0, digits);
    return std::nearbyint(x * f) / f;  // halves to even, like Python
}

bool wholeNumber(const QJsonValue &v, qint64 *out) {
    if (!v.isDouble()) return false;
    const double d = v.toDouble();
    if (d != std::floor(d) || std::fabs(d) > 9e15) return false;
    *out = static_cast<qint64>(d);
    return true;
}

}  // namespace py
