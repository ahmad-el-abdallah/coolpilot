#include "restorer.h"

#include "filetype.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QProcess>
#include <QStorageInfo>
#include <QTextStream>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

constexpr int MOST_PROBLEMS = 100;

bool writeAll(int fd, const char *bytes, qint64 length) {
    while (length > 0) {
        const ssize_t n = ::write(fd, bytes, size_t(length));
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        bytes += n;
        length -= n;
    }
    return true;
}

} // namespace

QString Restorer::safeName(const QString &name) {
    QString safe;
    for (const QChar c : name) {
        // Also the marks that make "photo<mark>gpj.exe" look like something else.
        const bool turnsText =
            (c.unicode() >= 0x202a && c.unicode() <= 0x202e) || (c.unicode() >= 0x2066 && c.unicode() <= 0x2069);
        safe += c == '/' || c == '\\' || c.category() == QChar::Other_Control || turnsText ? QChar('_') : c;
    }
    safe = safe.trimmed();
    if (safe.isEmpty() || safe == "." || safe == "..") return "_";
    // 255 bytes is the most a name may have; room is left for " (123)". The extension stays.
    const QString extension = filetype::extensionOf(safe);
    const QString tail = extension.isEmpty() ? QString() : safe.right(extension.size() + 1);
    QString stem = safe.chopped(tail.size());
    while (!stem.isEmpty() && QFile::encodeName(stem + tail).size() > 235)
        stem.chop(stem.back().isLowSurrogate() ? 2 : 1);
    return stem + tail;
}

QString Restorer::folderFor(const QString &folder) {
    QString at = m_folder;
    for (const QString &part : folder.split('/', Qt::SkipEmptyParts)) {
        at += '/' + safeName(part);
        // Each step is a real folder made here. A restored file with the folder's name is stepped around.
        for (int n = 2; QFileInfo::exists(at) && !QFileInfo(at).isDir(); ++n) at += QString(" (%1)").arg(n);
        if (!QDir().mkpath(at)) return m_folder;
    }
    return at;
}

Restorer::Outcome Restorer::write(const Entry &e, const QString &path, QString *why) {
    // No "executable" for anything from an old drive.
    const int out =
        ::open(QFile::encodeName(path).constData(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644);
    if (out < 0) {
        *why = QString::fromLocal8Bit(strerror(errno));
        return Outcome::Failed;
    }
    bool gaps = false, written = true;
    if (e.compressedId) {
        QProcess tool;
        tool.start(QCoreApplication::applicationFilePath(),
                   {"cat", m_drive, QString::number(e.volume), QString::number(e.compressedId)});
        qint64 total = 0;
        while (written && !m_stop && (tool.waitForReadyRead(60000) || tool.bytesAvailable())) {
            const QByteArray part = tool.readAllStandardOutput();
            written = writeAll(out, part.constData(), part.size());
            total += part.size();
            m_bytes += part.size();
        }
        if (tool.state() != QProcess::NotRunning && !tool.waitForFinished(2000)) {
            tool.kill();
            tool.waitForFinished(2000);
        }
        gaps = total < e.size;
    } else if (!e.inlined.isEmpty()) {
        written = writeAll(out, e.inlined.constData(), e.inlined.size());
        m_bytes += e.inlined.size();
    } else {
        QByteArray buffer(1 << 20, Qt::Uninitialized);
        qint64 left = e.size;
        for (const Run &r : e.runs) {
            for (qint64 at = 0; written && at < r.length && left > 0 && !m_stop;) {
                qint64 want = std::min<qint64>({buffer.size(), r.length - at, left});
                ssize_t got = r.from < 0 ? 0 : pread(m_fd, buffer.data(), size_t(want), off_t(r.from + at));
                if (r.from < 0) {
                    memset(buffer.data(), 0, size_t(want));
                    got = want;
                } else if (got <= 0) { // a bad place: zeros instead of the smallest piece, so the rest stays in place
                    want = std::min<qint64>(want, 4096 - (r.from + at) % 4096);
                    got = pread(m_fd, buffer.data(), size_t(want), off_t(r.from + at));
                    if (got <= 0) {
                        memset(buffer.data(), 0, size_t(want));
                        got = want;
                        gaps = true;
                    }
                }
                written = writeAll(out, buffer.constData(), got);
                at += got;
                left -= got;
                m_bytes += got;
            }
        }
        gaps = gaps || left > 0;
    }
    if (!written) *why = QString::fromLocal8Bit(strerror(errno));
    if (written && e.time > 0) {
        const timespec times[2] = {{e.time, 0}, {e.time, 0}};
        futimens(out, times);
    }
    if (::close(out) != 0 && written) {
        *why = QString::fromLocal8Bit(strerror(errno));
        written = false;
    }
    return !written ? Outcome::Failed : gaps ? Outcome::Gaps : Outcome::Whole;
}

Restorer::Report Restorer::run(const QVector<Entry> &entries) {
    Report report;
    if (QFileInfo::exists(m_folder) || !QDir().mkpath(m_folder)) {
        report.error = "Can't make the folder " + m_folder;
        return report;
    }
    // Written here first, so that a half-written file never looks finished. Not "<name>.part": an old Downloads folder
    // has real files called that.
    const QString part = m_folder + "/.unfinished.coolpilot";
    QStringList lines;
    QHash<QString, int> used; // the next number for a name that is taken: thousands of files may share one
    const auto problem = [&](const QString &name, const QString &why) {
        if (report.problems.size() < MOST_PROBLEMS) report.problems << QJsonObject{{"name", name}, {"why", why}};
    };
    for (const Entry &e : entries) {
        if (m_stop) break;
        const QString folder = folderFor(e.folder), name = safeName(e.name);
        const QString extension = filetype::extensionOf(name);
        const QString stem = extension.isEmpty() ? name : name.chopped(extension.size() + 1);
        QString path = folder + '/' + name;
        for (int &n = used[path]; path == part || QFileInfo(path).isSymLink() || QFileInfo::exists(path);) {
            n = std::max(n + 1, 2);
            path = QString("%1/%2 (%3)%4").arg(folder, stem).arg(n).arg(extension.isEmpty() ? "" : '.' + extension);
        }
        const QString shown = path.mid(m_folder.size() + 1);
        QString why;
        Outcome outcome = write(e, part, &why);
        if (m_stop) {
            QFile::remove(part);
            break;
        }
        if (outcome != Outcome::Failed && ::rename(QFile::encodeName(part), QFile::encodeName(path)) != 0) {
            why = QString::fromLocal8Bit(strerror(errno));
            outcome = Outcome::Failed;
        }
        if (outcome == Outcome::Failed) {
            QFile::remove(part);
            ++report.failed;
            problem(shown, why);
            lines << "FAILED    " + shown + ": " + why;
            // Out of room: every file after this one would fail as well.
            if (QStorageInfo(m_folder).bytesAvailable() < 1'000'000) {
                report.error = "There is no room left in " + m_folder;
                break;
            }
            continue;
        }
        const filetype::Check check = filetype::check(path);
        if (outcome == Outcome::Gaps) {
            ++report.damaged;
            problem(shown, "Part of it couldn't be read or is missing.");
            lines << "DAMAGED   " + shown;
        } else if (check == filetype::Check::Good) { // proof beats what the drive's records say
            ++report.verified;
            lines << "VERIFIED  " + shown;
        } else if (check == filetype::Check::Bad || e.state == Entry::State::Damaged || e.state == Entry::State::Lost) {
            ++report.damaged;
            problem(shown, check == filetype::Check::Bad ? "Its contents aren't whole."
                                                         : "Another file used part of its space.");
            lines << "DAMAGED   " + shown;
        } else {
            ++report.restored;
            lines << "RESTORED  " + shown;
        }
        ++m_files;
    }
    report.stopped = m_stop;
    report.bytes = m_bytes;
    QFile list(m_folder + "/CoolPilot report.txt");
    if (!list.exists() && list.open(QIODevice::WriteOnly)) {
        QTextStream(&list)
            << "VERIFIED: a checksum inside the file proves it is whole.\n"
               "RESTORED: written completely, but this kind of file can't be proved. Open it to be sure.\n"
               "DAMAGED: part of it is missing or belongs to another file.\n\n"
            << lines.join('\n') << '\n';
    }
    const int fd = ::open(QFile::encodeName(m_folder).constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd >= 0) {
        syncfs(fd); // on the disk before anyone unplugs anything
        ::close(fd);
    }
    return report;
}
