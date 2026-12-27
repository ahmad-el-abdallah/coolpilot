#include "gpumode.h"

#include "displaybackends.h"
#include "pyformat.h"
#include "session.h"
#include "sysfs.h"
#include "tuning.h"
#include "userfiles.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QRegularExpression>
#include <algorithm>
#include <pwd.h>
#include <unistd.h>

namespace gpuMode {

namespace {

const QStringList MODES{QStringLiteral("dgpu"), QStringLiteral("igpu")};
const QString UWSM_ENV_REL = QStringLiteral(".config/uwsm/env-hyprland.d/90-coolpilot-gpu");
const QString HYPR_LUA_REL = QStringLiteral(".config/hypr/hyprland.lua");
const QString BEGIN = QStringLiteral("-- BEGIN COOLPILOT DESKTOP GPU (managed by CoolPilot - edits only this block) --");
const QString END = QStringLiteral("-- END COOLPILOT DESKTOP GPU --");

QRegularExpression blockRe() {
    return QRegularExpression(QStringLiteral("\\n?") + QRegularExpression::escape(BEGIN) + QStringLiteral(".*?") + QRegularExpression::escape(END) + QStringLiteral("\\n?"),
                              QRegularExpression::DotMatchesEverythingOption);
}

QJsonValue orNull(const QString &s) { return s.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(s); }

struct Devices {
    std::optional<QJsonObject> igpu, dgpu;
};

// The integrated and the NVIDIA GPU, from the PCI devices
Devices gpuDevices() {
    Devices out;
    for (const QString &d : sysfs::glob(QStringLiteral("sys/bus/pci/devices/*"))) {
        const auto vendorText = sysfs::read(d + QStringLiteral("/vendor"));
        const auto classText = sysfs::read(d + QStringLiteral("/class"));
        if (!vendorText || !classText) continue;
        const QString vendor = vendorText->toLower(), cls = classText->toLower();
        if (!cls.startsWith(QLatin1String("0x03"))) continue;
        const QString pci = QFileInfo(d).fileName();
        QStringList cards = QDir(sysfs::abs(d + QStringLiteral("/drm"))).entryList({QStringLiteral("card[0-9]*")}, QDir::AllEntries | QDir::System | QDir::NoDotAndDotDot);
        std::sort(cards.begin(), cards.end());
        const QJsonValue card = cards.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(cards.first());
        if (vendor == QLatin1String("0x10de") && !out.dgpu) out.dgpu = QJsonObject{{"vendor", "nvidia"}, {"name", "NVIDIA dGPU"}, {"pci", pci}, {"card", card}};
        else if (vendor == QLatin1String("0x1002") && !out.igpu) out.igpu = QJsonObject{{"vendor", "amd"}, {"name", "AMD Radeon iGPU"}, {"pci", pci}, {"card", card}, {"vaapi", "radeonsi"}};
        else if (vendor == QLatin1String("0x8086") && !out.igpu) out.igpu = QJsonObject{{"vendor", "intel"}, {"name", "Intel iGPU"}, {"pci", pci}, {"card", card}, {"vaapi", "iHD"}};
    }
    return out;
}

// Which GPU drives the built-in laptop panel (eDP), if known
QString displayOwner(const Devices &g) {
    for (const QString &rel : sysfs::glob(QStringLiteral("sys/class/drm/card*-eDP-*/status"))) {
        if (sysfs::read(rel).value_or(QString()) != QLatin1String("connected")) continue;
        const QString connector = QFileInfo(sysfs::abs(rel)).dir().dirName();
        const QString card = connector.section(QLatin1Char('-'), 0, 0);
        if (g.igpu && (*g.igpu)["card"].toString() == card && (*g.igpu)["card"].isString()) return QStringLiteral("igpu");
        if (g.dgpu && (*g.dgpu)["card"].toString() == card && (*g.dgpu)["card"].isString()) return QStringLiteral("dgpu");
    }
    return {};
}

struct User {
    uint uid = 0;
    QString home;
    QString rundir;   // empty: none
};

// The desktop user owning Hyprland, else the first logged-in one, else (not as root) whoever runs this
std::optional<User> targetUser() {
    const auto sessions = session::sessions();
    std::optional<QPair<uint, QString>> chosen;
    for (const auto &s : sessions)
        if (session::hyprSignaturePublic(s.second)) {
            chosen = s;
            break;
        }
    if (!chosen && !sessions.isEmpty()) chosen = sessions.first();
    if (!chosen && ::geteuid() != 0) chosen = QPair<uint, QString>{::geteuid(), QString()};
    if (!chosen) return std::nullopt;
    if (!::getpwuid(chosen->first)) return std::nullopt;
    return User{chosen->first, session::home(chosen->first), chosen->second};
}

// The environment of the user's running Hyprland, if any
std::optional<QHash<QString, QString>> hyprlandEnv(uint uid) {
    const QString proc = sysfs::abs(QStringLiteral("proc"));
    for (const QString &pid : QDir(proc).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
        bool isNumber = false;
        pid.toLongLong(&isNumber);
        if (!isNumber) continue;
        const QString dir = proc + QLatin1Char('/') + pid;
        if (QFileInfo(dir).ownerId() != uid) continue;
        QFile comm(dir + QStringLiteral("/comm"));
        if (!comm.open(QIODevice::ReadOnly) || QString::fromUtf8(comm.readAll()).trimmed() != QLatin1String("Hyprland")) continue;
        QFile environ(dir + QStringLiteral("/environ"));
        if (!environ.open(QIODevice::ReadOnly)) continue;
        QHash<QString, QString> env;
        for (const QByteArray &part : environ.readAll().split('\0')) {
            const int eq = part.indexOf('=');
            if (eq >= 0) env.insert(QString::fromUtf8(part.left(eq)), QString::fromUtf8(part.mid(eq + 1)));
        }
        return env;
    }
    return std::nullopt;
}

QString configuredMode(const QString &home, uint uid) {
    const auto text = userFiles::read(QDir(home).filePath(UWSM_ENV_REL), uid);
    if (!text) return QStringLiteral("dgpu");
    return text->contains(QLatin1String("Desktop GPU mode: igpu")) || text->contains(QLatin1String("AQ_DRM_DEVICES=")) ? QStringLiteral("igpu") : QStringLiteral("dgpu");
}

QString activeMode(uint uid, const Devices &g, const QString &owner) {
    const auto env = hyprlandEnv(uid);
    if (!env) return {};
    const QString drm = env->value(QStringLiteral("AQ_DRM_DEVICES"));
    if (!drm.isEmpty()) {
        const QString first = drm.section(QLatin1Char(':'), 0, 0);
        if (g.igpu && (*g.igpu)["card"].isString() && first.endsWith(QLatin1Char('/') + (*g.igpu)["card"].toString())) return QStringLiteral("igpu");
        if (g.dgpu && (*g.dgpu)["card"].isString() && first.endsWith(QLatin1Char('/') + (*g.dgpu)["card"].toString())) return QStringLiteral("dgpu");
    }
    if (env->value(QStringLiteral("__GLX_VENDOR_LIBRARY_NAME")) == QLatin1String("nvidia") || env->value(QStringLiteral("LIBVA_DRIVER_NAME")) == QLatin1String("nvidia"))
        return QStringLiteral("dgpu");
    if (MODES.contains(owner)) return owner;
    return QStringLiteral("dgpu");
}

QString fileReason(const userFiles::FileFailure &e) { return e.reason.isEmpty() ? e.message : e.reason; }

void updateHyprLua(const QString &home, uint uid, const QString &mode, const QString &vaapi) {
    const QString luaPath = QDir(home).filePath(HYPR_LUA_REL);
    if (!QFileInfo::exists(luaPath)) return;
    const auto current = userFiles::read(luaPath, uid);
    if (!current) throw Failure{QStringLiteral("couldn't read hyprland.lua")};
    const QString text = *current;
    const QRegularExpression re = blockRe();
    QString newText;
    if (mode == QLatin1String("igpu")) {
        const QString block = BEGIN + QStringLiteral("\n-- Override Omarchy nvidia.lua when rendering the desktop on the iGPU.\nhl.env(\"LIBVA_DRIVER_NAME\", \"") + vaapi +
                              QStringLiteral("\")\nhl.env(\"__GLX_VENDOR_LIBRARY_NAME\", \"mesa\")\n") + END + QStringLiteral("\n");
        const auto m = re.match(text);
        if (m.hasMatch()) {
            newText = text.left(m.capturedStart()) + QStringLiteral("\n") + block + text.mid(m.capturedEnd());
        } else {
            const QString sep = text.isEmpty() ? QString() : text.endsWith(QLatin1Char('\n')) ? QStringLiteral("\n") : QStringLiteral("\n\n");
            newText = text + sep + block;
        }
    } else {
        if (!re.match(text).hasMatch()) return;
        qsizetype last = 0;
        auto it = re.globalMatch(text);
        while (it.hasNext()) {
            const auto m = it.next();
            newText += text.mid(last, m.capturedStart() - last) + QStringLiteral("\n");
            last = m.capturedEnd();
        }
        newText += text.mid(last);
        while (newText.endsWith(QLatin1Char('\n'))) newText.chop(1);
        newText += QStringLiteral("\n");
    }
    if (newText == text) return;
    try {
        userFiles::backUp(luaPath, uid);
        userFiles::write(luaPath, newText, uid);
    } catch (const userFiles::FileFailure &e) {
        throw Failure{QStringLiteral("couldn't update hyprland.lua (%1)").arg(fileReason(e))};
    }
}

}  // namespace

QJsonObject describe() {
    const Devices g = gpuDevices();
    const QString owner = displayOwner(g);
    const auto user = targetUser();
    const QJsonValue igpu = g.igpu ? QJsonValue(*g.igpu) : QJsonValue(QJsonValue::Null), dgpu = g.dgpu ? QJsonValue(*g.dgpu) : QJsonValue(QJsonValue::Null);
    if (!g.igpu || !g.dgpu || !user)
        return {{"available", false}, {"configured", "dgpu"}, {"active", QJsonValue::Null}, {"restart_required", false}, {"display_owner", orNull(owner)},
                {"igpu", igpu}, {"dgpu", dgpu}, {"env_file", QJsonValue::Null}};
    const QString configured = configuredMode(user->home, user->uid);
    const QString active = activeMode(user->uid, g, owner);
    return {{"available", true}, {"configured", configured}, {"active", orNull(active)}, {"restart_required", !active.isEmpty() && active != configured},
            {"display_owner", orNull(owner)}, {"igpu", igpu}, {"dgpu", dgpu}, {"env_file", QDir(user->home).filePath(UWSM_ENV_REL)}};
}

bool available() {
    const Devices g = gpuDevices();
    return g.igpu && g.dgpu && targetUser();
}

QJsonObject setMode(const QString &mode) {
    if (!MODES.contains(mode)) throw Failure{QStringLiteral("invalid desktop GPU mode '%1' (expected 'dgpu' or 'igpu')").arg(mode)};
    const Devices g = gpuDevices();
    if (!g.igpu || !g.dgpu) throw Failure{QStringLiteral("desktop GPU switching needs both an integrated GPU and an NVIDIA GPU")};
    const auto user = targetUser();
    if (!user) throw Failure{QStringLiteral("no logged-in desktop user found")};
    const QString envPath = QDir(user->home).filePath(UWSM_ENV_REL);
    const QString vaapi = g.igpu->contains(QStringLiteral("vaapi")) ? (*g.igpu)["vaapi"].toString() : QStringLiteral("radeonsi");
    try {
        if (mode == QLatin1String("igpu")) {
            const QString igpuPath = QStringLiteral("/dev/dri/by-path/pci-%1-card").arg((*g.igpu)["pci"].toString());
            const QString dgpuPath = QStringLiteral("/dev/dri/by-path/pci-%1-card").arg((*g.dgpu)["pci"].toString());
            const QString content = QStringLiteral("# Managed by CoolPilot (Desktop GPU mode: igpu)\n") +
                                    QStringLiteral("_cp_igpu=$(readlink -f \"%1\" 2>/dev/null || true)\n").arg(igpuPath) +
                                    QStringLiteral("_cp_dgpu=$(readlink -f \"%1\" 2>/dev/null || true)\n").arg(dgpuPath) +
                                    QStringLiteral("if [ -n \"$_cp_igpu\" ] && [ -n \"$_cp_dgpu\" ]; then\n"
                                                   "  export AQ_DRM_DEVICES=\"${_cp_igpu}:${_cp_dgpu}\"\n"
                                                   "elif [ -n \"$_cp_igpu\" ]; then\n"
                                                   "  export AQ_DRM_DEVICES=\"${_cp_igpu}\"\n"
                                                   "fi\n"
                                                   "unset _cp_igpu _cp_dgpu\n") +
                                    QStringLiteral("export LIBVA_DRIVER_NAME=%1\n").arg(vaapi) + QStringLiteral("unset __GLX_VENDOR_LIBRARY_NAME\n");
            userFiles::write(envPath, content, user->uid);
        } else if (QFileInfo::exists(envPath)) {
            userFiles::remove(envPath, user->uid);
        }
    } catch (const userFiles::FileFailure &e) {
        throw Failure{QStringLiteral("couldn't update %1 (%2)").arg(UWSM_ENV_REL, fileReason(e))};
    }
    updateHyprLua(user->home, user->uid, mode, vaapi);
    return describe();
}

QJsonObject restartSession() {
    const auto user = targetUser();
    if (!user || user->rundir.isEmpty()) throw Failure{QStringLiteral("no active desktop session found to restart")};
    if (displays::onPath(QStringLiteral("uwsm"))) {
        session::startAsUser(user->uid, user->rundir, {QStringLiteral("uwsm"), QStringLiteral("stop")});
        return {{"restarting", true}, {"method", "uwsm"}};
    }
    const auto sig = session::hyprSignaturePublic(user->rundir);
    if (sig && displays::onPath(QStringLiteral("hyprctl"))) {
        session::startAsUser(user->uid, user->rundir, {QStringLiteral("hyprctl"), QStringLiteral("dispatch"), QStringLiteral("exit")}, {QStringLiteral("HYPRLAND_INSTANCE_SIGNATURE=") + *sig});
        return {{"restarting", true}, {"method", "hyprctl"}};
    }
    throw Failure{QStringLiteral("neither uwsm nor hyprctl was found to restart the session")};
}

}  // namespace gpuMode
