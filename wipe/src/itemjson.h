#pragma once

#include <QJsonObject>
#include <QString>

#include "driveinfo.h"
#include "scanner.h"

// The words for a scanned item that the check command and the worker have in common.
QString mediaId(Media media);
// What is in the item: its type, sizes, counts and the programs that have it open.
void addContents(QJsonObject &object, const ScanItem &item);
