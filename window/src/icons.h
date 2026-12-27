#pragma once

#include <QQuickImageProvider>

// image://icon/<name>/<rrggbb>: one of src/icons/*.svg drawn in that colour.
class IconProvider : public QQuickImageProvider {
public:
    IconProvider() : QQuickImageProvider(QQuickImageProvider::Image) {}
    QImage requestImage(const QString &id, QSize *size, const QSize &requested) override;
};
