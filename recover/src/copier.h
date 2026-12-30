#pragma once

#include <QObject>
#include <QProcess>

// Copies a whole drive into one file with GNU ddrescue, which reads what is easy first and comes back for the bad
// places. Its map beside the copy lets a stopped copy go on where it was.
class Copier : public QObject {
    Q_OBJECT
public:
    explicit Copier(QObject *parent = nullptr);
    ~Copier() override;

    static QString program(); // "" when ddrescue isn't installed

    void start(const QString &drive, const QString &copy);
    void stop();
    void end(); // stops, waits for it and says nothing more
    double percent() const { return m_percent; }
    bool secondPass() const { return m_second; }

    // The last "pct rescued" in what ddrescue printed, or -1
    static double parsePercent(const QByteArray &output);
    // What the map says could not be read, in bytes
    static qint64 unread(const QString &map);

signals:
    void finished(bool complete, const QString &error);

private:
    void run();

    QProcess m_process;
    QString m_drive, m_copy;
    double m_percent = 0;
    bool m_second = false, m_stopped = false;
};
