#include "carver.h"

#include "filetype.h"

#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QStorageInfo>

#include <algorithm>
#include <csignal>
#include <sys/prctl.h>

namespace {
constexpr qint64 KEEP_FREE = 2'000'000'000; // never fill the disk the desktop runs from
// Records of a filesystem, which PhotoRec offers as files. A formatted drive has hundreds of thousands.
const QSet<QString> NOT_FILES{"mft", "fat", "ext"};
} // namespace

Carver::Carver(QObject *parent) : QObject(parent) {
    m_timer.setInterval(1000);
    connect(&m_timer, &QTimer::timeout, this, &Carver::collect);
    connect(&m_process, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        m_timer.stop();
        collect();
        QDir(m_work).removeRecursively();
        if (!m_stopped && m_error.isEmpty() && (status == QProcess::CrashExit || code != 0))
            m_error = "The deep scan stopped early (PhotoRec ended by itself). What it found is kept.";
        emit finished(m_error);
    });
}

Carver::~Carver() { end(); }

void Carver::end() {
    m_process.disconnect(this);
    if (m_process.state() != QProcess::NotRunning) {
        m_process.kill();
        m_process.waitForFinished(5000);
    }
    if (!m_work.isEmpty()) QDir(m_work).removeRecursively();
}

QString Carver::program() { return QStandardPaths::findExecutable("photorec"); }

void Carver::start(const QString &image, qint64 offset, bool freeSpaceOnly, const QString &work) {
    m_work = work;
    m_offset = offset;
    m_error.clear();
    m_readTo.clear();
    m_stopped = false;
    QDir(work).removeRecursively();
    QDir().mkpath(work);
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert("TERM", "dumb");
    m_process.setProcessEnvironment(env);
    m_process.setWorkingDirectory(work); // where it keeps its notes
    m_process.setStandardInputFile(QProcess::nullDevice());
    m_process.setStandardOutputFile(QProcess::nullDevice());
    m_process.setStandardErrorFile(QProcess::nullDevice());
    m_process.setChildProcessModifier([] { prctl(PR_SET_PDEATHSIG, SIGKILL); });
    // Its usual file types, not all of them: the rest have such short signatures that they are found everywhere.
    m_process.start(program(),
                    {"/d", work + "/found", "/cmd", image,
                     QString("partition_none,options,%1,search").arg(freeSpaceOnly ? "freespace" : "wholespace")});
    if (!m_process.waitForStarted(5000)) {
        QDir(work).removeRecursively();
        emit finished("PhotoRec can't start: " + m_process.errorString());
        return;
    }
    m_timer.start();
}

void Carver::stop() {
    m_stopped = true;
    if (m_process.state() != QProcess::NotRunning) m_process.terminate();
}

QVector<Entry> Carver::parseReport(const QByteArray &piece, qint64 offset, qsizetype *used, QStringList *files) {
    static const QByteArray OPEN = "<fileobject>", CLOSE = "</fileobject>";
    static const QRegularExpression name("<filename>([^<]*)</filename>"), size("<filesize>(\\d+)</filesize>"),
        run("<byte_run offset='(\\d+)' img_offset='(\\d+)' len='(\\d+)'"), titled("^[a-z]\\d+_(.+)$");
    QVector<Entry> entries;
    *used = 0;
    for (;;) {
        const qsizetype from = piece.indexOf(OPEN, *used), to = piece.indexOf(CLOSE, *used);
        if (from < 0 || to < 0) break;
        const QString block = QString::fromUtf8(piece.mid(from, to - from));
        *used = to + CLOSE.size();
        QString file = name.match(block).captured(1);
        file.replace("&lt;", "<").replace("&gt;", ">").replace("&quot;", "\"").replace("&amp;", "&");
        if (files) *files << file;
        Entry e;
        e.size = size.match(block).captured(1).toLongLong();
        qint64 expected = 0;
        bool whole = true;
        for (auto it = run.globalMatch(block); it.hasNext();) {
            const auto m = it.next();
            whole = whole && m.captured(1).toLongLong() == expected;
            e.runs << Run{offset + m.captured(2).toLongLong(), m.captured(3).toLongLong()};
            expected += e.runs.last().length;
        }
        if (e.size <= 0 || e.runs.isEmpty() || !whole || expected < e.size) continue;
        const QString extension = filetype::extensionOf(file);
        if (NOT_FILES.contains(extension)) continue;
        const QString stem = extension.isEmpty() ? file : file.chopped(extension.size() + 1);
        const auto title = titled.match(stem); // from inside the file, as the name of a document
        e.name = title.hasMatch() ? title.captured(1)
                                  : filetype::kindOf(extension).replace("other", "file") + '-' + stem.mid(1);
        if (!extension.isEmpty()) e.name += '.' + extension;
        e.named = false;
        e.state = Entry::State::Good;
        e.volume = offset;
        entries << e;
    }
    return entries;
}

void Carver::collect() {
    QVector<Entry> all;
    for (const QString &folder : QDir(m_work).entryList({"found.*"}, QDir::Dirs)) {
        const QString at = m_work + '/' + folder;
        QFile report(at + "/report.xml");
        if (!report.open(QIODevice::ReadOnly) || !report.seek(m_readTo.value(folder))) continue;
        qsizetype used = 0;
        QStringList files;
        all += parseReport(report.readAll(), m_offset, &used, &files);
        m_readTo[folder] += used;
        // A file is in the report once PhotoRec is done with it.
        for (const QString &f : std::as_const(files))
            if (!f.contains('/')) QFile::remove(at + '/' + f);
    }
    if (!all.isEmpty()) emit found(all);
    if (m_process.state() != QProcess::NotRunning && !m_stopped && QStorageInfo(m_work).bytesAvailable() < KEEP_FREE) {
        m_error =
            "The deep scan stopped: it needs room for one found file at a time on this computer, and there is less "
            "than 2 GB free. What it found is kept.";
        stop();
    }
}
