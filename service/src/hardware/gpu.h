#pragma once
// The NVIDIA GPU: its power state and, when it is awake, what nvidia-smi says.
#include <QJsonObject>
#include <QString>

#include <optional>

namespace gpu {
std::optional<QString> powerState();
QJsonObject snapshot();
QJsonValue recentTemp(); // at most half a minute old; null while the card sleeps
} // namespace gpu
