#pragma once
// Which GPU renders the desktop: the NVIDIA dGPU or the AMD/Intel iGPU (a port of backend/coolpilot/desktop/gpu_mode.py).
// Two files in the user's home, read at the next Hyprland start: ~/.config/uwsm/env-hyprland.d/90-coolpilot-gpu and a block in ~/.config/hypr/hyprland.lua.
#include <QJsonObject>
#include <QString>

namespace gpuMode {

QJsonObject describe();
bool available();                              // an integrated and an NVIDIA GPU, and a desktop user to configure
QJsonObject setMode(const QString &mode);      // throws Failure
QJsonObject restartSession();                  // throws Failure

}  // namespace gpuMode
