#include "disks.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <mntent.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>

namespace {

QString blockName(dev_t number) {
    const QString link = QString("/sys/dev/block/%1:%2").arg(major(number)).arg(minor(number));
    return QFileInfo(QFileInfo(link).canonicalFilePath()).fileName();
}

// btrfs and some others give files a device number of their own: the mount table knows the drive behind it.
QString sourceOfMount(const QByteArray &path) {
    const QByteArray real = QFile::encodeName(QFileInfo(QFile::decodeName(path)).canonicalFilePath());
    QByteArray best, source;
    FILE *table = setmntent("/proc/self/mounts", "r");
    if (!table) return {};
    while (const mntent *m = getmntent(table)) {
        const QByteArray at = m->mnt_dir;
        if ((at == "/" || real == at || real.startsWith(at + '/')) && at.size() >= best.size()) {
            best = at;
            source = m->mnt_fsname;
        }
    }
    endmntent(table);
    struct stat info{};
    if (!source.startsWith("/dev/") || stat(source.constData(), &info) != 0 || !S_ISBLK(info.st_mode)) return {};
    return blockName(info.st_rdev);
}

} // namespace

QSet<QString> disksUnder(const QString &name) {
    if (name.isEmpty()) return {};
    const QString folder = QFileInfo("/sys/class/block/" + name).canonicalFilePath();
    if (folder.isEmpty()) return {};
    if (QFileInfo::exists(folder + "/partition")) return disksUnder(QFileInfo(QFileInfo(folder).path()).fileName());
    const QStringList below = QDir(folder + "/slaves").entryList(QDir::AllEntries | QDir::NoDotAndDotDot);
    if (below.isEmpty()) return {name};
    QSet<QString> all;
    for (const QString &b : below) all += disksUnder(b);
    return all;
}

QSet<QString> disksOf(const QByteArray &path) {
    struct stat info{};
    if (stat(path.constData(), &info) != 0) return {};
    QString name = blockName(info.st_dev);
    if (name.isEmpty()) name = sourceOfMount(path);
    return disksUnder(name);
}
