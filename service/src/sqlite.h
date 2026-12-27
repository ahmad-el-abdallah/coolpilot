#pragma once
// A small wrapper over the system's libsqlite3: the black box file is the stored format, so Python (and the sqlite3 tool) can read it too.
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QVariantList>

struct sqlite3;

namespace sqlite {

struct Error {
    QString message;
};

class Database {
public:
    explicit Database(const QString &path);   // throws Error
    ~Database();
    Database(const Database &) = delete;
    Database &operator=(const Database &) = delete;

    void exec(const QString &sql, const QVariantList &args = {});                  // throws Error; one statement
    void script(const QString &sql);                                                // throws Error; several statements, no arguments
    QList<QJsonObject> rows(const QString &sql, const QVariantList &args = {});     // each row by column name; NULL as null
    QVariant scalar(const QString &sql, const QVariantList &args = {});             // first column of the first row, invalid if none or NULL

private:
    sqlite3 *m_db = nullptr;
};

}  // namespace sqlite
