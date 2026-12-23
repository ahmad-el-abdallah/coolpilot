#pragma once

#include <QByteArrayList>
#include <QJsonObject>

#include "deletedscan.h"
#include "scanner.h"

// Commands that need no display. Everything here only looks.
bool isCommand(const QByteArray &argument);
int runCommand(const QByteArrayList &arguments);

QJsonObject toJson(const ScanItem &item);
const char *usage();
