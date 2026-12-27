#include "base/sqlite.h"

#include <QJsonValue>
#include <QMetaType>

#include <sqlite3.h>

namespace sqlite {

namespace {

struct Statement {
    sqlite3_stmt *s = nullptr;
    ~Statement() { sqlite3_finalize(s); }
};

QString lastError(sqlite3 *db) { return QString::fromUtf8(sqlite3_errmsg(db)); }

void prepare(sqlite3 *db, Statement &st, const QString &sql, const QVariantList &args) {
    const QByteArray text = sql.toUtf8();
    if (sqlite3_prepare_v2(db, text.constData(), static_cast<int>(text.size()), &st.s, nullptr) != SQLITE_OK)
        throw Error{lastError(db)};
    for (int i = 0; i < args.size(); ++i) {
        const QVariant &v = args[i];
        int rc = SQLITE_OK;
        if (!v.isValid() || v.isNull()) {
            rc = sqlite3_bind_null(st.s, i + 1);
        } else {
            switch (v.typeId()) {
            case QMetaType::Int:
            case QMetaType::UInt:
            case QMetaType::LongLong:
            case QMetaType::ULongLong:
            case QMetaType::Bool: rc = sqlite3_bind_int64(st.s, i + 1, v.toLongLong()); break;
            case QMetaType::Double:
            case QMetaType::Float: rc = sqlite3_bind_double(st.s, i + 1, v.toDouble()); break;
            default: {
                const QByteArray t = v.toString().toUtf8();
                rc = sqlite3_bind_text(st.s, i + 1, t.constData(), static_cast<int>(t.size()), SQLITE_TRANSIENT);
            }
            }
        }
        if (rc != SQLITE_OK) throw Error{lastError(db)};
    }
}

QJsonValue column(sqlite3_stmt *s, int i) {
    switch (sqlite3_column_type(s, i)) {
    case SQLITE_INTEGER: return static_cast<double>(sqlite3_column_int64(s, i));
    case SQLITE_FLOAT: return sqlite3_column_double(s, i);
    case SQLITE_TEXT:
        return QString::fromUtf8(reinterpret_cast<const char *>(sqlite3_column_text(s, i)), sqlite3_column_bytes(s, i));
    default: return QJsonValue::Null;
    }
}

} // namespace

Database::Database(const QString &path) {
    if (sqlite3_open_v2(path.toUtf8().constData(), &m_db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr) !=
        SQLITE_OK) {
        const QString why = m_db ? lastError(m_db) : QStringLiteral("out of memory");
        sqlite3_close(m_db);
        m_db = nullptr;
        throw Error{why};
    }
    sqlite3_busy_timeout(m_db, 10000);
}

Database::~Database() { sqlite3_close(m_db); }

void Database::exec(const QString &sql, const QVariantList &args) {
    Statement st;
    prepare(m_db, st, sql, args);
    int rc;
    while ((rc = sqlite3_step(st.s)) == SQLITE_ROW) {
    }
    if (rc != SQLITE_DONE) throw Error{lastError(m_db)};
}

void Database::script(const QString &sql) {
    char *err = nullptr;
    if (sqlite3_exec(m_db, sql.toUtf8().constData(), nullptr, nullptr, &err) != SQLITE_OK) {
        const QString why = err ? QString::fromUtf8(err) : lastError(m_db);
        sqlite3_free(err);
        throw Error{why};
    }
}

QList<QJsonObject> Database::rows(const QString &sql, const QVariantList &args) {
    Statement st;
    prepare(m_db, st, sql, args);
    QList<QJsonObject> out;
    int rc;
    const int n = sqlite3_column_count(st.s);
    while ((rc = sqlite3_step(st.s)) == SQLITE_ROW) {
        QJsonObject row;
        for (int i = 0; i < n; ++i) row.insert(QString::fromUtf8(sqlite3_column_name(st.s, i)), column(st.s, i));
        out.append(row);
    }
    if (rc != SQLITE_DONE) throw Error{lastError(m_db)};
    return out;
}

QVariant Database::scalar(const QString &sql, const QVariantList &args) {
    Statement st;
    prepare(m_db, st, sql, args);
    const int rc = sqlite3_step(st.s);
    if (rc == SQLITE_DONE) return {};
    if (rc != SQLITE_ROW) throw Error{lastError(m_db)};
    switch (sqlite3_column_type(st.s, 0)) {
    case SQLITE_INTEGER: return static_cast<qlonglong>(sqlite3_column_int64(st.s, 0));
    case SQLITE_FLOAT: return sqlite3_column_double(st.s, 0);
    case SQLITE_TEXT: return QString::fromUtf8(reinterpret_cast<const char *>(sqlite3_column_text(st.s, 0)));
    default: return {};
    }
}

} // namespace sqlite
