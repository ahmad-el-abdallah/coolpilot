#pragma once
// Images: listing, pulling, removing, pruning.
#include "api.h"

#include <QByteArray>
#include <QJsonObject>
#include <QString>

namespace docker {

// docker.utils.convert_filters: {"dangling": false, "label": ["a"], "n": 3} -> {"dangling": ["false"], "label": ["a"],
// "n": ["3"]}
QByteArray convertFilters(const QJsonObject &filters);

void listImages(const api::Done &done);
void pullImage(const QString &image, const api::Done &done);
void removeImage(const QString &ref, bool force, const api::Done &done);
void pruneImages(const QJsonObject &filters, const api::Done &done);

} // namespace docker
