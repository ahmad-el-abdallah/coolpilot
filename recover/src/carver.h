#pragma once

#include "entry.h"

#include <QHash>
#include <QObject>
#include <QProcess>
#include <QTimer>

// The deep scan: PhotoRec looks for files by how their contents begin. It writes every file it finds to a folder, which
// for a big drive could need as much room as the drive itself. Its report says where on the drive each file is, so
// only that is kept and the copy is deleted at once; restoring reads the drive again.
class Carver : public QObject {
    Q_OBJECT
public:
    explicit Carver(QObject *parent = nullptr);
    ~Carver() override;

    static QString program(); // "" when PhotoRec isn't installed

    // Looks in `image`, which begins at `offset` on the drive. `freeSpaceOnly` needs a filesystem PhotoRec knows.
    // `work` is an empty folder for its files.
    void start(const QString &image, qint64 offset, bool freeSpaceOnly, const QString &work);
    void stop();
    void end(); // stops at once, waits for it and says nothing more

    // The files named in a piece of PhotoRec's report, and how much of the piece was used up
    static QVector<Entry> parseReport(const QByteArray &piece, qint64 offset, qsizetype *used,
                                      QStringList *files = nullptr);

signals:
    void found(const QVector<Entry> &entries);
    void finished(const QString &error);

private:
    void collect();

    QProcess m_process;
    QTimer m_timer;
    QString m_work, m_error;
    qint64 m_offset = 0;
    QHash<QString, qint64> m_readTo; // for each report
    bool m_stopped = false;
};
