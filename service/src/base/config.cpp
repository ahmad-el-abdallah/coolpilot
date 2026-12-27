#include "base/config.h"

#include "base/jsonutil.h"

#include <QDebug>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>

#include <utility>

namespace config {

namespace {

QString g_dir = QStringLiteral("/etc/coolpilot");
QString g_failure; // why the last save failed

bool failed(const QSaveFile &f) {
    g_failure = QStringLiteral("%1: %2").arg(f.fileName(), f.errorString());
    qWarning().noquote() << "coolpilotd: couldn't save" << g_failure;
    return false;
}

} // namespace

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
    QSaveFile f(path(name)); // written beside it, then renamed over: a freeze never leaves half a file
    if (!f.open(QIODevice::WriteOnly)) return failed(f);
    const QJsonDocument doc = data.isArray() ? QJsonDocument(data.toArray()) : QJsonDocument(data.toObject());
    f.write(doc.toJson(QJsonDocument::Indented));
    return f.commit() || failed(f);
}

QString takeFailure() { return std::exchange(g_failure, QString()); }

QJsonObject get() {
    const QJsonValue v = load(QStringLiteral("config.json"), QJsonObject());
    return v.isObject() ? v.toObject() : QJsonObject();
}

QJsonObject update(const QJsonObject &changes) {
    QJsonObject c = get();
    json::merge(c, changes);
    save(QStringLiteral("config.json"), c);
    return c;
}

} // namespace config
