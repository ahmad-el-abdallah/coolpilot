#include "hardware/sysfs.h"

#include <QFile>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <glob.h>
#include <unistd.h>

namespace sysfs {

namespace {

QString g_root = QStringLiteral("/");

} // namespace

void setRoot(const QString &root) {
    g_root = root.isEmpty() ? QStringLiteral("/") : root;
    while (g_root.size() > 1 && g_root.endsWith(QLatin1Char('/'))) g_root.chop(1);
}

QString abs(const QString &rel) {
    return g_root == QLatin1String("/") ? QLatin1Char('/') + rel : g_root + QLatin1Char('/') + rel;
}

std::optional<QString> read(const QString &rel) {
    QFile f(abs(rel));
    if (!f.open(QIODevice::ReadOnly)) return std::nullopt;
    const QByteArray data = f.readAll();
    if (f.error() != QFileDevice::NoError) return std::nullopt;
    return QString::fromUtf8(data).trimmed();
}

std::optional<qint64> readInt(const QString &rel) {
    const auto v = read(rel);
    if (!v) return std::nullopt;
    bool ok = false;
    const qint64 n = v->toLongLong(&ok);
    return ok ? std::optional<qint64>(n) : std::nullopt;
}

QString write(const QString &rel, const QString &value) {
    const QByteArray path = QFile::encodeName(abs(rel));
    const int fd = ::open(path.constData(), O_WRONLY | O_TRUNC | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0) return QString::fromLocal8Bit(std::strerror(errno));
    const QByteArray data = value.toUtf8();
    const ssize_t n = ::write(fd, data.constData(), static_cast<size_t>(data.size()));
    const int err = errno;
    ::close(fd);
    if (n != data.size()) return QString::fromLocal8Bit(std::strerror(n < 0 ? err : EIO));
    return {};
}

bool exists(const QString &rel) { return ::access(QFile::encodeName(abs(rel)).constData(), F_OK) == 0; }

QStringList glob(const QString &pattern) {
    glob_t g{};
    QStringList out;
    if (::glob(QFile::encodeName(abs(pattern)).constData(), GLOB_NOSORT, nullptr, &g) == 0) {
        const QString prefix = abs(QString());
        for (size_t i = 0; i < g.gl_pathc; ++i) {
            const QString full = QString::fromLocal8Bit(g.gl_pathv[i]);
            out << full.mid(prefix.size());
        }
    }
    ::globfree(&g);
    std::sort(out.begin(), out.end(), [](const QString &a, const QString &b) { return a.toUtf8() < b.toUtf8(); });
    return out;
}

QStringList cpuPolicies(const QString &file) {
    return glob(QStringLiteral("sys/devices/system/cpu/cpu[0-9]*/cpufreq/") + file);
}

QStringList findAllHwmon(const QString &name) {
    QStringList out;
    for (const QString &d : glob(QStringLiteral("sys/class/hwmon/hwmon*")))
        if (read(d + QStringLiteral("/name")) == name) out << d;
    return out;
}

std::optional<QString> findHwmon(const QString &name) {
    const QStringList all = findAllHwmon(name);
    return all.isEmpty() ? std::nullopt : std::optional<QString>(all.first());
}

std::optional<QString> powerSupply(const QString &kind, const QString &want) {
    QStringList found;
    for (const QString &d : glob(QStringLiteral("sys/class/power_supply/*")))
        if (read(d + QStringLiteral("/type")) == kind && read(d + QStringLiteral("/scope")) != QLatin1String("Device"))
            found << d;
    if (!want.isEmpty())
        std::stable_sort(found.begin(), found.end(), [&](const QString &a, const QString &b) {
            return exists(a + QLatin1Char('/') + want) && !exists(b + QLatin1Char('/') + want);
        });
    return found.isEmpty() ? std::nullopt : std::optional<QString>(found.first());
}

std::optional<QString> battery() {
    return powerSupply(QStringLiteral("Battery"), QStringLiteral("charge_control_end_threshold"));
}

bool onAc() {
    const auto ac = powerSupply(QStringLiteral("Mains"));
    return ac && read(*ac + QStringLiteral("/online")) == QLatin1String("1");
}

std::optional<QString> firstBacklight() {
    const QStringList found = glob(QStringLiteral("sys/class/backlight/*"));
    return found.isEmpty() ? std::nullopt : std::optional<QString>(found.first());
}

std::optional<QString> kbdBacklightDir() {
    const QStringList found = glob(QStringLiteral("sys/class/leds/*::kbd_backlight"));
    if (found.isEmpty()) return std::nullopt;
    for (const QString &d : found)
        if (d.startsWith(QLatin1String("sys/class/leds/asus::"))) return d;
    return found.first();
}

qint64 numberAfterColon(const QString &line) {
    const QStringList v = line.mid(line.indexOf(QLatin1Char(':')) + 1).split(QLatin1Char(' '), Qt::SkipEmptyParts);
    return v.isEmpty() ? 0 : v.first().toLongLong();
}

QHash<QString, qint64> meminfo() {
    QHash<QString, qint64> out;
    for (const QString &line : read(QStringLiteral("proc/meminfo")).value_or(QString()).split(QLatin1Char('\n')))
        if (line.contains(QLatin1Char(':')))
            out[line.section(QLatin1Char(':'), 0, 0).trimmed()] = numberAfterColon(line);
    return out;
}

} // namespace sysfs
