#include "config.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>

namespace config {

static QString g_dir = QStringLiteral("/etc/coolpilot");

void setDir(const QString &dir) { g_dir = dir; }

QString path(const QString &name) { return QDir(g_dir).filePath(name); }

QJsonValue load(const QString &name, const QJsonValue &fallback) {
    QFile f(path(name));
    if (!f.open(QIODevice::ReadOnly)) return fallback;
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &err);
    if (err.error != QJsonParseError::NoError) return fallback;
    return doc.isObject() ? QJsonValue(doc.object()) : QJsonValue(doc.array());
}

bool save(const QString &name, const QJsonValue &data) {
    QDir().mkpath(g_dir);
    QSaveFile f(path(name));   // written beside it, then renamed over: a freeze never leaves half a file
    if (!f.open(QIODevice::WriteOnly)) return false;
    const QJsonDocument doc = data.isArray() ? QJsonDocument(data.toArray()) : QJsonDocument(data.toObject());
    f.write(doc.toJson(QJsonDocument::Indented));
    return f.commit();
}

QJsonObject get() {
    const QJsonValue v = load(QStringLiteral("config.json"), QJsonObject());
    return v.isObject() ? v.toObject() : QJsonObject();
}

QJsonObject update(const QJsonObject &changes) {
    QJsonObject c = get();
    for (auto it = changes.begin(); it != changes.end(); ++it) c.insert(it.key(), it.value());
    save(QStringLiteral("config.json"), c);
    return c;
}

}  // namespace config
