#include "copier.h"

#include <QFile>
#include <QRegularExpression>
#include <QStandardPaths>

#include <csignal>
#include <sys/prctl.h>

Copier::Copier(QObject *parent) : QObject(parent) {
    m_process.setProcessChannelMode(QProcess::MergedChannels);
    connect(&m_process, &QProcess::readyReadStandardOutput, this, [this] {
        const double p = parsePercent(m_process.readAllStandardOutput());
        if (p >= 0) m_percent = p;
    });
    connect(&m_process, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        if (m_stopped) return emit finished(false, {});
        if (status == QProcess::CrashExit || code != 0)
            return emit finished(false,
                                 "The copy stopped (ddrescue ended with an error). Is the drive still connected, and "
                                 "is there room for the copy? Start again to go on where it was.");
        if (!m_second && unread(m_copy + ".map") > 0) {
            m_second = true;
            return run();
        }
        emit finished(true, {});
    });
}

Copier::~Copier() { end(); }

void Copier::end() {
    m_process.disconnect(this);
    if (m_process.state() == QProcess::NotRunning) return;
    m_process.terminate(); // it saves its map
    if (!m_process.waitForFinished(10000)) m_process.kill();
    m_process.waitForFinished(2000);
}

QString Copier::program() { return QStandardPaths::findExecutable("ddrescue"); }

void Copier::start(const QString &drive, const QString &copy) {
    m_drive = drive;
    m_copy = copy;
    m_percent = 0;
    m_second = m_stopped = false;
    run();
}

void Copier::run() {
    m_process.setStandardInputFile(QProcess::nullDevice());
    m_process.setChildProcessModifier([] { prctl(PR_SET_PDEATHSIG, SIGTERM); });
    // First everything that reads well, then the bad places once more, piece by piece.
    m_process.start(program(),
                    {"--sparse", m_second ? "--retry-passes=1" : "--no-scrape", m_drive, m_copy, m_copy + ".map"});
    if (!m_process.waitForStarted(5000)) emit finished(false, "ddrescue can't start: " + m_process.errorString());
}

void Copier::stop() {
    m_stopped = true;
    if (m_process.state() != QProcess::NotRunning) m_process.terminate();
}

double Copier::parsePercent(const QByteArray &output) {
    static const QRegularExpression percent("pct rescued:\\s*([\\d.]+)%");
    double last = -1;
    for (auto it = percent.globalMatch(QString::fromLatin1(output)); it.hasNext();)
        last = it.next().captured(1).toDouble();
    return last;
}

qint64 Copier::unread(const QString &map) {
    QFile f(map);
    if (!f.open(QIODevice::ReadOnly)) return 0;
    qint64 bytes = 0;
    bool first = true;
    while (!f.atEnd()) {
        const QByteArrayList words = f.readLine().simplified().split(' ');
        if (words.first().startsWith('#')) continue;
        if (first) { // where it is now
            first = false;
            continue;
        }
        // position, size, status: + is done, everything else isn't
        if (words.size() >= 3 && words[2] != "+") bytes += words[1].toLongLong(nullptr, 0);
    }
    return bytes;
}
