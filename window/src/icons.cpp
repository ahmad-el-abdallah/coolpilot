#include "icons.h"

#include <QFile>
#include <QPainter>
#include <QSvgRenderer>

QImage IconProvider::requestImage(const QString &id, QSize *size, const QSize &requested) {
    QFile file(QStringLiteral(":/icons/") + id.section('/', 0, 0) + QStringLiteral(".svg"));
    QByteArray svg = file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    const QByteArray colour = "#" + id.section('/', 1, 1).toLatin1();
    svg.replace("#000", colour);
    const QSize box = requested.isEmpty() ? QSize(20, 20) : requested;
    if (size)
        *size = box;
    QImage image(box, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    QSvgRenderer(svg).render(&painter);
    return image;
}
