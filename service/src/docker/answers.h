#pragma once
// What the Docker calls share: answering, reading the Engine's JSON the way Python's dict.get() did, and the words for a failed call.
#include "api.h"
#include "docker/engine.h"

#include <QJsonObject>
#include <QJsonValue>
#include <QString>

namespace docker {

void say(const api::Done &done, int status, const QJsonValue &body);
void fail(const api::Done &done, const QString &message, int status = 400);

// dict.get(key, fallback): the value when the key is there (even null), the fallback when it is not
QJsonValue get(const QJsonObject &o, const char *key, const QJsonValue &fallback = QJsonValue(QJsonValue::Null));
QJsonObject obj(const QJsonValue &v);
// `value or fallback`
QJsonValue orElse(const QJsonValue &v, const QJsonValue &fallback);
// A yes/no in a query, as the SDK writes it
QString flag(bool on);
QByteArray compact(const QJsonObject &o);

// "2026-12-20T10:11:12.123456789Z" -> "2026-12-20 10:11:12"
QString shortTime(const QJsonValue &v);
// What to tell the person when a call failed; `missing` names what was looked up
QString apiError(const engine::Response &r, const QString &missing);

}  // namespace docker
