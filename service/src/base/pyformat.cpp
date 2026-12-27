#include "base/pyformat.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <charconv>
#include <cmath>

namespace py {

namespace {

// int(text), with Python's words for why not in `error`
bool intFromText(const QString &text, qint64 *out, QString *error) {
    bool good = false;
    const qint64 n = text.trimmed().toLongLong(&good);
    if (!good || text.trimmed().isEmpty()) {
        if (error) *error = QStringLiteral("invalid literal for int() with base 10: %1").arg(repr(text));
        return false;
    }
    *out = n;
    return true;
}

} // namespace

QString repr(const QString &s) {
    const bool single = s.contains(QLatin1Char('\'')) && !s.contains(QLatin1Char('"'));
    const QChar q = single ? QLatin1Char('"') : QLatin1Char('\'');
    QString out(q);
    for (const QChar c : s) {
        if (c == QLatin1Char('\\'))
            out += QStringLiteral("\\\\");
        else if (c == q)
            out += QString(QLatin1Char('\\')) + c;
        else if (c == QLatin1Char('\n'))
            out += QStringLiteral("\\n");
        else
            out += c;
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
    return std::nearbyint(x * f) / f; // halves to even
}

bool wholeNumber(const QJsonValue &v, qint64 *out) {
    if (!v.isDouble()) return false;
    const double d = v.toDouble();
    if (d != std::floor(d) || std::fabs(d) > 9e15) return false;
    *out = static_cast<qint64>(d);
    return true;
}

bool intFromValue(const QJsonValue &v, qint64 *out, QString *error) {
    switch (v.type()) {
    case QJsonValue::Bool: *out = v.toBool() ? 1 : 0; return true;
    case QJsonValue::Double: *out = static_cast<qint64>(v.toDouble()); return true;
    case QJsonValue::String: return intFromText(v.toString(), out, error);
    default: break;
    }
    if (error) {
        const char *kind = v.isArray() ? "list" : v.isObject() ? "dict" : "NoneType";
        *error = QStringLiteral("int() argument must be a string, a bytes-like object or a real number, not '%1'")
                     .arg(QLatin1String(kind));
    }
    return false;
}

QString floatRepr(double d) {
    char buf[64];
    const auto r = std::to_chars(buf, buf + sizeof buf, d);
    QString s = QString::fromLatin1(buf, static_cast<qsizetype>(r.ptr - buf));
    if (!s.contains(QLatin1Char('.')) && !s.contains(QLatin1Char('e')) && !s.contains(QLatin1Char('n')) &&
        !s.contains(QLatin1Char('i')))
        s += QStringLiteral(".0");
    return s;
}

bool floatFromValue(const QJsonValue &v, double *out, QString *error) {
    switch (v.type()) {
    case QJsonValue::Double: *out = v.toDouble(); return true;
    case QJsonValue::Bool: *out = v.toBool() ? 1.0 : 0.0; return true;
    case QJsonValue::String: {
        bool ok = false;
        const double d = v.toString().trimmed().toDouble(&ok);
        if (!ok) {
            *error = QStringLiteral("could not convert string to float: %1").arg(repr(v.toString()));
            return false;
        }
        *out = d;
        return true;
    }
    case QJsonValue::Array:
        *error = QStringLiteral("float() argument must be a string or a real number, not 'list'");
        return false;
    case QJsonValue::Object:
        *error = QStringLiteral("float() argument must be a string or a real number, not 'dict'");
        return false;
    default:
        *error = QStringLiteral("float() argument must be a string or a real number, not 'NoneType'");
        return false;
    }
}

} // namespace py
