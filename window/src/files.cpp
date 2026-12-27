#include "files.h"

#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QPageLayout>
#include <QPageSize>
#include <QPdfWriter>
#include <QStandardPaths>
#include <QTextDocument>
#include <QVariantMap>

namespace {

constexpr qint64 MAX_BYTES = 256 * 1024;

// A free name for `name` in the Downloads folder.
QString downloadPath(const QString &name, QString *folder) {
    QString dir = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    if (dir.isEmpty()) dir = QDir::homePath();
    QDir().mkpath(dir);
    *folder = dir;
    const QFileInfo base(name);
    QString path = dir + QLatin1Char('/') + base.fileName();
    for (int n = 1; QFileInfo::exists(path); ++n)
        path = dir + QLatin1Char('/') + base.completeBaseName() + QStringLiteral(" (%1).").arg(n) + base.suffix();
    return path;
}

} // namespace

QVariantMap Files::read(const QString &path) const {
    QString p = path.trimmed();
    if (p.startsWith(QStringLiteral("~/"))) p = QDir::homePath() + p.mid(1);
    if (p.isEmpty())
        return {{QStringLiteral("error"), QStringLiteral("Type where the file is, such as ~/Downloads/input.lua")}};
    const QFileInfo info(p);
    if (!info.isFile()) return {{QStringLiteral("error"), QStringLiteral("There is no file at %1").arg(p)}};
    if (info.size() > MAX_BYTES)
        return {{QStringLiteral("error"), QStringLiteral("That file is too big for a settings file")}};
    QFile f(p);
    if (!f.open(QIODevice::ReadOnly)) return {{QStringLiteral("error"), QStringLiteral("Couldn't open %1").arg(p)}};
    return {{QStringLiteral("text"), QString::fromUtf8(f.readAll())}, {QStringLiteral("path"), p}};
}

QVariantMap Files::savePdf(const QString &name, const QString &html) const {
    QString dir;
    const QString path = downloadPath(name, &dir);
    {
        QPdfWriter pdf(path);
        pdf.setPageSize(QPageSize(QPageSize::A4));
        pdf.setPageMargins(QMarginsF(16, 16, 16, 16), QPageLayout::Millimeter);
        pdf.setTitle(QFileInfo(name).completeBaseName());
        QTextDocument doc;
        doc.setHtml(html);
        doc.print(&pdf);
    }
    if (!QFileInfo(path).isFile() || QFileInfo(path).size() == 0)
        return {{QStringLiteral("error"), QStringLiteral("Couldn't save into %1").arg(dir)}};
    return {{QStringLiteral("path"), path}};
}

QVariantMap Files::saveDownload(const QString &name, const QString &text) const {
    QString dir;
    const QString path = downloadPath(name, &dir);
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::NewOnly) || f.write(text.toUtf8()) < 0)
        return {{QStringLiteral("error"), QStringLiteral("Couldn't save into %1").arg(dir)}};
    return {{QStringLiteral("path"), path}};
}

void Files::copy(const QString &text) const { QGuiApplication::clipboard()->setText(text); }
