#include "docker/answers.h"

#include "api.h"
#include "base/pyformat.h"
#include "docker/engine.h"

#include <QJsonDocument>
#include <QJsonObject>

namespace docker {

using api::Done;
using engine::Response;

void say(const Done &done, int status, const QJsonValue &body) { done(Reply{status, body}); }
void fail(const Done &done, const QString &message, int status) { say(done, status, QJsonObject{{"error", message}}); }

QJsonValue get(const QJsonObject &o, const char *key, const QJsonValue &fallback) {
    const QString k = QLatin1String(key);
    return o.contains(k) ? o.value(k) : fallback;
}
QJsonObject obj(const QJsonValue &v) { return v.toObject(); }
QJsonValue orElse(const QJsonValue &v, const QJsonValue &fallback) { return py::truthy(v) ? v : fallback; }

QString flag(bool on) { return on ? QStringLiteral("True") : QStringLiteral("False"); }

QByteArray compact(const QJsonObject &o) { return QJsonDocument(o).toJson(QJsonDocument::Compact); }

QString shortTime(const QJsonValue &v) { return v.toString().left(19).replace(QLatin1Char('T'), QLatin1Char(' ')); }

QString apiError(const Response &r, const QString &missing) {
    if (r.status == 404 || r.failure().contains(QLatin1String("404")))
        return QStringLiteral("%1 not found").arg(missing);
    return QStringLiteral("Docker API error: %1").arg(r.failure());
}

} // namespace docker
