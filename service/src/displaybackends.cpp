#include "displaybackends.h"

#include "session.h"

#include <QDir>
#include <QFile>

namespace displays {

std::optional<Found> find() {
    for (const auto &s : session::sessions()) {
        if (session::hyprSignaturePublic(s.second)) return Found{&hyprland, {s.first, s.second, {}}};
    }
    return std::nullopt;
}

}  // namespace displays
