#include "processes.h"

#include "pyformat.h"
#include "sysfs.h"
#include "tuning.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>

namespace processes {

namespace {

qint64 meminfoNumber(const QString &line) {
    const QStringList v = line.mid(line.indexOf(QLatin1Char(':')) + 1).split(QLatin1Char(' '), Qt::SkipEmptyParts);
    return v.isEmpty() ? 0 : v.first().toLongLong();
}

QHash<QString, qint64> readMeminfo() {
    QHash<QString, qint64> out;
    for (const QString &line : sysfs::read(QStringLiteral("proc/meminfo")).value_or(QString()).split(QLatin1Char('\n')))
        if (line.contains(QLatin1Char(':'))) out[line.section(QLatin1Char(':'), 0, 0).trimmed()] = meminfoNumber(line);
    return out;
}

QByteArray readRaw(const QString &rel, bool *ok) {
    QFile f(sysfs::abs(rel));
    *ok = f.open(QIODevice::ReadOnly);
    return *ok ? f.readAll() : QByteArray();
}

struct Info {
    qint64 pid = 0, rssKb = 0;
    QString name, cmdline;
};

}  // namespace

QJsonObject list(int limit) {
    const QHash<QString, qint64> mem = readMeminfo();
    const qint64 total = mem.value(QStringLiteral("MemTotal"), 0);
    QList<Info> procs;
    for (const QString &entry : QDir(sysfs::abs(QStringLiteral("proc"))).entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        bool isPid = false;
        const qint64 pid = entry.toLongLong(&isPid);
        if (!isPid || entry.isEmpty() || !entry.at(0).isDigit()) continue;
        bool ok = false;
        const QString status = QString::fromUtf8(readRaw(QStringLiteral("proc/%1/status").arg(entry), &ok));
        if (!ok) continue;
        Info info;
        info.pid = pid;
        for (const QString &line : status.split(QLatin1Char('\n'))) {
            if (line.startsWith(QLatin1String("VmRSS:"))) info.rssKb = meminfoNumber(line);
            else if (line.startsWith(QLatin1String("Name:"))) info.name = line.mid(5).trimmed();
        }
        if (info.rssKb == 0) continue;
        const QByteArray raw = readRaw(QStringLiteral("proc/%1/cmdline").arg(entry), &ok);
        QStringList parts;
        for (const QByteArray &p : raw.split('\0'))
            if (!p.isEmpty()) parts << QString::fromUtf8(p);
        info.cmdline = parts.isEmpty() ? QStringLiteral("[%1]").arg(info.name) : parts.join(QLatin1Char(' ')).left(200);
        procs.append(info);
    }
    std::stable_sort(procs.begin(), procs.end(), [](const Info &a, const Info &b) { return a.rssKb > b.rssKb; });

    QJsonArray rows;
    for (int i = 0; i < procs.size() && i < limit; ++i) {
        const Info &p = procs[i];
        rows.append(QJsonObject{{"pid", static_cast<double>(p.pid)}, {"name", p.name}, {"rss_kb", static_cast<double>(p.rssKb)},
                                {"rss_gb", py::round(static_cast<double>(p.rssKb) / 1024 / 1024, 2)},
                                {"pct_mem", total ? py::round(static_cast<double>(p.rssKb) / static_cast<double>(total) * 100, 1) : 0.0}, {"cmdline", p.cmdline}});
    }

    const qint64 swapTotal = mem.value(QStringLiteral("SwapTotal"), 0), swapFree = mem.value(QStringLiteral("SwapFree"), 0), used = swapTotal - swapFree;
    const auto gb = [](qint64 kb) { return py::round(static_cast<double>(kb) / 1024 / 1024, 2); };
    return {{"processes", rows},
            {"swap", QJsonObject{{"total_kb", static_cast<double>(swapTotal)}, {"used_kb", static_cast<double>(used)}, {"free_kb", static_cast<double>(swapFree)},
                                 {"total_gb", gb(swapTotal)}, {"used_gb", gb(used)}, {"free_gb", gb(swapFree)},
                                 {"pct_used", swapTotal ? QJsonValue(py::round(static_cast<double>(used) / static_cast<double>(swapTotal) * 100, 1)) : QJsonValue(0)}}}};
}

QJsonObject dropCaches(bool compact) {
    const auto write = [](const QString &rel, const char *text, int *err) {
        const QByteArray path = QFile::encodeName(sysfs::abs(rel));
        const int fd = ::open(path.constData(), O_WRONLY | O_TRUNC | O_CREAT | O_CLOEXEC, 0644);
        if (fd < 0) { *err = errno; return false; }
        const ssize_t n = ::write(fd, text, std::strlen(text));
        *err = errno;
        ::close(fd);
        return n == static_cast<ssize_t>(std::strlen(text));
    };
    const auto before = readMeminfo();
    int err = 0;
    if (!write(QStringLiteral("proc/sys/vm/drop_caches"), "3\n", &err))
        throw Failure{QStringLiteral("drop_caches failed: [Errno %1] %2: %3").arg(err).arg(QString::fromLocal8Bit(std::strerror(err)), py::repr(sysfs::abs(QStringLiteral("proc/sys/vm/drop_caches"))))};
    if (compact) write(QStringLiteral("proc/sys/vm/compact_memory"), "1\n", &err);  // not fatal
    const auto after = readMeminfo();

    const auto cached = [](const QHash<QString, qint64> &m) { return m.value(QStringLiteral("Cached"), 0) + m.value(QStringLiteral("SReclaimable"), 0); };
    const qint64 freed = std::max<qint64>(0, cached(before) - cached(after));
    const auto gbOf = [](const QHash<QString, qint64> &m) {
        QJsonObject o;
        for (const char *k : {"MemTotal", "MemFree", "MemAvailable", "Cached", "Buffers", "SReclaimable"})
            if (m.contains(QLatin1String(k))) o[QLatin1String(k)] = py::round(static_cast<double>(m[QLatin1String(k)]) / 1024 / 1024, 2);
        return o;
    };
    return {{"freed_kb", static_cast<double>(freed)}, {"freed_gb", py::round(static_cast<double>(freed) / 1024 / 1024, 2)}, {"before", gbOf(before)}, {"after", gbOf(after)}};
}

}  // namespace processes
