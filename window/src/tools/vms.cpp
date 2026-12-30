// The Virtual machines page: VirtualBox's machines, their settings and their windows, as the user. Making a machine is
// in vmcreate.cpp, the command itself in vbox.cpp.
//
// Why "separate" is the default everywhere here: VirtualBox's window can crash (a bug in its Qt code, seen when the
// window changes size), and in the usual "gui" way the machine runs inside that same process and is lost with it
// ("Aborted"). Started as "separate" the machine is a process of its own, and a window that crashed is opened again.
#include "terminalsetup.h"
#include "usertools.h"
#include "vbox.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>
#include <QStorageInfo>
#include <QThread>
#include <QTimer>

#include <algorithm>
#include <memory>

namespace usertools::vms {
namespace {

using Values = QHash<QString, QString>;

constexpr qint64 SLOW_FACTS_MS = 60000;
constexpr qint64 SETTLED_MS = 120000; // from Windows' first sign-in to the end of the scripts of its setup, amply
const QString SEPARATE = QStringLiteral("separate");
const QStringList SHARING{QStringLiteral("disabled"), QStringLiteral("hosttoguest"), QStringLiteral("guesttohost"),
                          QStringLiteral("bidirectional")};
const QStringList GRAPHICS{QStringLiteral("vmsvga"), QStringLiteral("vboxsvga"), QStringLiteral("vboxvga")};

// ---- the laptop

QString statusFile() {
    const QString home = qEnvironmentVariable("COOLPILOT_VM_HOME");
    return (home.isEmpty() ? QDir::homePath() : home) + QStringLiteral("/.local/share/coolpilot/virtualbox.status");
}
TerminalSetup g_setup(statusFile, 2 * 3600);

bool driverLoaded() {
    const QString given = qEnvironmentVariable("COOLPILOT_VBOXDRV");
    return QFileInfo::exists(given.isEmpty() ? QStringLiteral("/dev/vboxdrv") : given);
}

int threads() { return std::max(1, QThread::idealThreadCount()); }

int cores() {
    static const int count = [] {
        QSet<QString> seen;
        const QString cpus = QStringLiteral("/sys/devices/system/cpu");
        for (const QString &cpu : QDir(cpus).entryList({QStringLiteral("cpu[0-9]*")}, QDir::Dirs)) {
            QString id;
            for (const char *part : {"physical_package_id", "core_id"}) {
                QFile f(QStringLiteral("%1/%2/topology/%3").arg(cpus, cpu, QLatin1String(part)));
                if (f.open(QIODevice::ReadOnly)) id += QString::fromLatin1(f.readAll()).trimmed() + QLatin1Char('/');
            }
            if (!id.isEmpty()) seen.insert(id);
        }
        return seen.isEmpty() ? threads() : int(seen.size());
    }();
    return count;
}

int memoryMb(const QString &what) {
    static const QRegularExpression number(QStringLiteral("(\\d+)"));
    for (const QString &line : readLines(QStringLiteral("/proc/meminfo")))
        if (line.startsWith(what + QLatin1Char(':'))) return int(number.match(line).captured(1).toLongLong() / 1024);
    return 0;
}

// What the distribution calls itself, and the command that installs VirtualBox on it ("" when its packages don't have
// it: then the page shows VirtualBox's own downloads)
QString installCommand() {
    const QString given = qEnvironmentVariable("COOLPILOT_OS_RELEASE");
    QString id;
    QStringList like;
    for (const QString &line : readLines(given.isEmpty() ? QStringLiteral("/etc/os-release") : given)) {
        QString value = line.section(QLatin1Char('='), 1).trimmed();
        value.remove(QLatin1Char('"'));
        if (line.startsWith(QLatin1String("ID="))) id = value;
        if (line.startsWith(QLatin1String("ID_LIKE="))) like = value.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    }
    const auto is = [&](const char *name) { return id == QLatin1String(name) || like.contains(QLatin1String(name)); };
    const QString load = QStringLiteral(" && sudo usermod -aG vboxusers \"$USER\" && sudo modprobe vboxdrv");
    if (is("arch"))
        return QStringLiteral("sudo pacman -S --needed virtualbox virtualbox-host-dkms "
                              "\"$(cat /usr/lib/modules/$(uname -r)/pkgbase)-headers\"") +
               load;
    if (id == QLatin1String("kali") || is("ubuntu"))
        return QStringLiteral("sudo apt-get update && sudo apt-get install -y virtualbox virtualbox-qt virtualbox-dkms "
                              "\"linux-headers-$(uname -r)\"") +
               load;
    if (id == QLatin1String("fedora"))
        return QStringLiteral("sudo dnf install -y \"https://mirrors.rpmfusion.org/free/fedora/"
                              "rpmfusion-free-release-$(rpm -E %fedora).noarch.rpm\" && sudo dnf install -y VirtualBox "
                              "akmod-VirtualBox \"kernel-devel-$(uname -r)\" && sudo akmods") +
               load;
    if (is("suse") || is("opensuse")) return QStringLiteral("sudo zypper install -y virtualbox virtualbox-qt") + load;
    return {};
}

QJsonArray installers() {
    QJsonArray rows;
    const QDir folder(downloads());
    for (const QFileInfo &f : folder.entryInfoList({QStringLiteral("*.iso")}, QDir::Files | QDir::Readable, QDir::Name))
        if (!f.fileName().startsWith(QLatin1String("VBoxGuestAdditions")))
            rows << QJsonObject{{"path", f.absoluteFilePath()}, {"name", f.fileName()}, {"bytes", double(f.size())}};
    return rows;
}

// ---- what VirtualBox says about itself, asked once a minute

struct Facts {
    qint64 at = 0;
    QString version, folder, frontend;
    QJsonArray adapters;
    QString adapter; // the card that is connected
};
Facts g_facts;

void facts(const std::function<void()> &then) {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (g_facts.at && now - g_facts.at < SLOW_FACTS_MS) return then();
    run({QStringLiteral("list"), QStringLiteral("systemproperties")}, [=](const Result &properties) {
        run({QStringLiteral("list"), QStringLiteral("bridgedifs")}, [=](const Result &cards) {
            run({QStringLiteral("--version")}, [=](const Result &version) {
                Facts f;
                const auto after = [](const QString &line) { return line.section(QLatin1Char(':'), 1).trimmed(); };
                for (const QString &line : splitLines(properties.out)) {
                    if (line.startsWith(QLatin1String("Default machine folder:"))) f.folder = after(line);
                    if (line.startsWith(QLatin1String("Default frontend:"))) f.frontend = after(line);
                }
                QString card;
                bool address = false;
                for (const QString &line : splitLines(cards.out)) {
                    if (line.startsWith(QLatin1String("Name:"))) {
                        card = after(line);
                        address = false;
                        f.adapters << card;
                    }
                    if (line.startsWith(QLatin1String("IPAddress:"))) address = after(line) != QLatin1String("0.0.0.0");
                    if (line.startsWith(QLatin1String("Status:")) && after(line) == QLatin1String("Up") && address &&
                        f.adapter.isEmpty())
                        f.adapter = card;
                }
                static const QRegularExpression number(QStringLiteral("(?:^|\\n)(\\d+\\.\\d+\\.\\d+)"));
                f.version = number.match(version.out).captured(1);
                if (properties.ok()) f.at = QDateTime::currentMSecsSinceEpoch();
                g_facts = f;
                then();
            });
        });
    });
}

bool survives(const QString &frontend) {
    const QString used = frontend.isEmpty() || frontend == QLatin1String("default") ? g_facts.frontend : frontend;
    return used == SEPARATE || used == QLatin1String("headless");
}

// Hyprland tiles windows: there a window's size is the tile's until it floats
bool onHyprland() {
    return !qEnvironmentVariableIsEmpty("HYPRLAND_INSTANCE_SIGNATURE") &&
           !systemTool(QStringLiteral("hyprctl")).isEmpty();
}

// ---- the machines

// Is it off, so that its settings can change?
bool isOff(const QString &state) { return state == QLatin1String("poweroff") || state == QLatin1String("aborted"); }

struct Drive {
    QString controller, port, device, medium;
};

// The disks, or the disc drives. Only a disc drive says whether it was ejected.
QList<Drive> drives(const Values &v, bool disc) {
    static const QRegularExpression slot(QStringLiteral("^(.+)-(\\d+)-(\\d+)$"));
    static const QRegularExpression detail(
        QStringLiteral("-(ImageUUID|IsEjected|nonrotational|discard|hot-pluggable|tempeject|dpt)$"));
    QStringList keys = v.keys();
    std::sort(keys.begin(), keys.end());
    QList<Drive> found;
    for (const QString &key : keys) {
        const auto m = slot.match(key);
        const QString medium = v.value(key);
        if (!m.hasMatch() || medium == QLatin1String("none") || detail.match(m.captured(1)).hasMatch()) continue;
        const QString ejected = QStringLiteral("%1-IsEjected-%2-%3").arg(m.captured(1), m.captured(2), m.captured(3));
        if (v.contains(ejected) != disc || (!disc && !medium.startsWith(QLatin1Char('/')))) continue;
        found << Drive{m.captured(1), m.captured(2), m.captured(3), medium};
    }
    return found;
}
Drive drive(const Values &v, bool disc) { return drives(v, disc).value(0); }

QJsonArray snapshots(const Values &v) {
    // SnapshotName, SnapshotName-1, SnapshotName-1-1, ...: the parent's number and the child's
    QStringList keys;
    for (auto it = v.begin(); it != v.end(); ++it)
        if (it.key().startsWith(QLatin1String("SnapshotName"))) keys << it.key().mid(12);
    std::sort(keys.begin(), keys.end());
    QJsonArray rows;
    for (const QString &at : keys) {
        const QString id = v.value(QStringLiteral("SnapshotUUID") + at);
        rows << QJsonObject{{"id", id},
                            {"name", v.value(QStringLiteral("SnapshotName") + at)},
                            {"note", v.value(QStringLiteral("SnapshotDescription") + at)},
                            {"current", id == v.value(QStringLiteral("CurrentSnapshotUUID"))}};
    }
    return rows;
}

// What `unattended install` left in the machine's folder: the answers for the setup, with the password in plain text
QStringList leftovers(const QString &id, const Values &v) {
    const QDir folder(QFileInfo(v.value(QStringLiteral("CfgFile"))).absolutePath());
    QStringList paths;
    for (const QString &name :
         folder.entryList({QStringLiteral("Unattended-%1-*").arg(id)}, QDir::Files | QDir::Hidden | QDir::System))
        paths << folder.filePath(name);
    return paths;
}

// Has its own setup finished? Guest Additions reach level 3 when someone is signed in on the finished system.
bool installing(const QString &id, const Values &v) {
    return v.value(QStringLiteral("GuestAdditionsRunLevel")).toInt() < 3 && !leftovers(id, v).isEmpty();
}

// Once the setup is over: takes the installer's discs out and deletes the files with the password
void tidyUp(const QString &id, const Values &v) {
    static QSet<QString> underWay;
    static QHash<QString, qint64> signedIn; // since when: the last script still reads from the disc after the sign-in
    const QStringList files = leftovers(id, v);
    if (files.isEmpty() || installing(id, v)) {
        signedIn.remove(id);
        return;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    static const QString waiting = qEnvironmentVariable("COOLPILOT_VM_SETTLED_MS");
    if (!signedIn.contains(id)) signedIn.insert(id, now);
    if (underWay.contains(id) || now - signedIn.value(id) < (waiting.isEmpty() ? SETTLED_MS : waiting.toLongLong()))
        return;
    QList<QStringList> commands;
    for (const Drive &d : drives(v, true))
        if (d.medium.startsWith(QLatin1Char('/')))
            commands << QStringList{QStringLiteral("storageattach"), id,
                                    QStringLiteral("--storagectl"),  d.controller,
                                    QStringLiteral("--port"),        d.port,
                                    QStringLiteral("--device"),      d.device,
                                    QStringLiteral("--type"),        QStringLiteral("dvddrive"),
                                    QStringLiteral("--medium"),      QStringLiteral("emptydrive"),
                                    QStringLiteral("--forceunmount")};
    underWay.insert(id);
    runAll(commands, [id, files](const QString &error) {
        underWay.remove(id);
        if (!error.isEmpty()) return; // a disc in use: the next look tries again
        for (const QString &path : files) {
            if (!path.endsWith(QLatin1String("iso"))) {
                QFile::remove(path);
                continue;
            }
            // VirtualBox lists it among its discs, and only forgets one it can still find
            run({QStringLiteral("closemedium"), QStringLiteral("dvd"), path},
                [path](const Result &) { QFile::remove(path); });
        }
    });
}

QJsonObject machine(const QString &id, const Values &v) {
    const QString state = v.value(QStringLiteral("VMState")), frontend = v.value(QStringLiteral("defaultfrontend"));
    const bool on = state == QLatin1String("running") || state == QLatin1String("paused");
    const qint64 window = on ? windowOf(id) : 0;
    static const QRegularExpression size(QStringLiteral("^\"?(\\d+),(\\d+)"));
    const auto mode = size.match(v.value(QStringLiteral("VideoMode")));
    const Drive disc = drive(v, true);
    const QString cpus = v.value(QStringLiteral("cpus")), nic = v.value(QStringLiteral("nic1"));
    return {{"id", id},
            {"name", v.value(QStringLiteral("name"))},
            {"os", v.value(QStringLiteral("ostype"))},
            {"state", state},
            {"off", isOff(state)},
            {"installing", installing(id, v)},
            {"window", window > 0},
            // is the machine safe from its own window, the way it runs now (or will start)?
            {"protected", survives(on && v.value(QStringLiteral("SessionName")).startsWith(QLatin1String("GUI/Qt"))
                                       ? QStringLiteral("gui")
                                       : frontend)},
            {"frontend", FRONTENDS.contains(frontend) ? frontend : QStringLiteral("default")},
            {"memory", v.value(QStringLiteral("memory")).toInt()},
            {"cpus", cpus.toInt()},
            {"vram", v.value(QStringLiteral("vram")).toInt()},
            {"graphics", v.value(QStringLiteral("graphicscontroller"))},
            {"accelerate3d", v.value(QStringLiteral("accelerate3d")) == QLatin1String("on")},
            {"audio", v.value(QStringLiteral("audio"))},
            {"network", nic},
            {"adapter", v.value(QStringLiteral("bridgeadapter1"))},
            {"clipboard", v.value(QStringLiteral("clipboard"))},
            {"draganddrop", v.value(QStringLiteral("draganddrop"))},
            {"additions", v.value(QStringLiteral("GuestAdditionsRunLevel")).toInt()},
            {"width", mode.captured(1).toInt()},
            {"height", mode.captured(2).toInt()},
            {"disc", disc.medium.startsWith(QLatin1Char('/')) ? QJsonValue(disc.medium) : QJsonValue(QJsonValue::Null)},
            {"has_drive", !disc.controller.isEmpty()},
            {"folder", QFileInfo(v.value(QStringLiteral("CfgFile"))).absolutePath()},
            {"snapshots", snapshots(v)}};
}

void showMachine(const QString &id, const std::function<void(const Result &, const Values &)> &then) {
    run({QStringLiteral("showvminfo"), id, QStringLiteral("--machinereadable")},
        [then](const Result &r) { then(r, r.ok() ? machineReadable(r.out) : Values{}); });
}

void machines(const std::function<void(const QJsonArray &, const QString &error)> &then) {
    run({QStringLiteral("list"), QStringLiteral("vms")}, [then](const Result &r) {
        if (!r.ok()) return then({}, r.error());
        static const QRegularExpression row(QStringLiteral("^\"(.*)\" \\{([0-9a-f-]{36})\\}$"));
        QList<QPair<QString, QString>> found;
        for (const QString &line : splitLines(r.out)) {
            const auto m = row.match(line);
            if (m.hasMatch()) found << qMakePair(m.captured(2), m.captured(1));
        }
        if (found.isEmpty()) return then({}, {});
        auto rows = std::make_shared<QList<QJsonObject>>(found.size());
        auto left = std::make_shared<qsizetype>(found.size());
        for (qsizetype i = 0; i < found.size(); ++i)
            showMachine(found[i].first, [=](const Result &one, const Values &v) {
                if (one.ok()) tidyUp(found[i].first, v);
                (*rows)[i] = one.ok() ? machine(found[i].first, v)
                                      : QJsonObject{{"id", found[i].first},
                                                    {"name", found[i].second},
                                                    {"state", QStringLiteral("inaccessible")},
                                                    {"off", true}};
                if (--*left) return;
                QJsonArray list;
                for (const QJsonObject &o : *rows) list << o;
                then(list, {});
            });
    });
}

QJsonObject preset(const QString &name, int disk, const QString &network) {
    const bool sound = QFileInfo::exists(qEnvironmentVariable("XDG_RUNTIME_DIR") + QStringLiteral("/pulse/native"));
    const int total = memoryMb(QStringLiteral("MemTotal"));
    return {{"name", name},
            {"memory", total >= 11000 ? 4096 : 2048},
            {"cpus", std::clamp(cores() / 2, 1, 8)},
            {"disk_gb", disk},
            {"vram", 128},
            {"audio", sound ? QStringLiteral("pulse") : QStringLiteral("default")},
            {"network", network},
            {"frontend", SEPARATE}};
}

void status(const Done &done) {
    const bool installed = !program().isEmpty();
    QJsonObject o{{"available", installed},
                  {"driver", driverLoaded()},
                  {"setup", g_setup.state()},
                  {"install_command", installCommand()},
                  {"job", job()}};
    if (!installed) return done(ok(o));
    facts([=] {
        machines([=](const QJsonArray &list, const QString &error) {
            QJsonObject all = o;
            QStorageInfo disk(g_facts.folder);
            for (QDir up(g_facts.folder); !disk.isValid() && up.cdUp();) disk.setPath(up.absolutePath());
            all["version"] = g_facts.version;
            all["error"] = error;
            all["machines"] = list;
            all["protect_new"] = g_facts.frontend == SEPARATE;
            all["installers"] = installers();
            all["host"] =
                QJsonObject{{"threads", threads()},
                            {"cores", cores()},
                            {"memory", memoryMb(QStringLiteral("MemTotal"))},
                            {"memory_free", memoryMb(QStringLiteral("MemAvailable"))},
                            {"disk_free", disk.isValid() ? QJsonValue(double(disk.bytesAvailable())) : QJsonValue()},
                            {"adapters", g_facts.adapters},
                            {"tiling", onHyprland()},
                            {"adapter", g_facts.adapter},
                            {"user", qEnvironmentVariable("USER").toLower()}};
            all["presets"] = QJsonObject{
                {"kali", preset(QStringLiteral("Kali Linux"), 100,
                                g_facts.adapter.isEmpty() ? QStringLiteral("nat") : QStringLiteral("bridged"))},
                {"windows", preset(QStringLiteral("Windows 10"), 60, QStringLiteral("nat"))},
                {"other", preset(QStringLiteral("My machine"), 40, QStringLiteral("nat"))}};
            done(ok(all));
        });
    });
}

void finish(const Done &done, const QString &error) {
    done(error.isEmpty() ? ok(QJsonObject{{"ok", true}}) : fail(error));
}

void finish(const Done &done, const Result &r) { finish(done, r.ok() ? QString() : r.error()); }

// ---- the window's size

// A window of Hyprland's: {address, floating, size: [w, h], monitor, scale}; empty when it isn't there, or on another
// desktop
void hyprlandWindow(const QString &id, const std::function<void(const QJsonObject &)> &then) {
    const qint64 pid = windowOf(id);
    if (!pid || !onHyprland()) return then({});
    const QString hyprctl = systemTool(QStringLiteral("hyprctl"));
    runProgram(
        hyprctl, {QStringLiteral("clients"), QStringLiteral("-j")},
        [=](const Result &r) {
            QJsonObject window;
            static const QRegularExpression good(QStringLiteral("^0x[0-9a-f]+$"));
            for (const QJsonValue &c : QJsonDocument::fromJson(r.out.toUtf8()).array())
                // the largest: a menu or a question of the machine's is a window too
                if (qint64(c.toObject()["pid"].toDouble()) == pid && good.match(c["address"].toString()).hasMatch() &&
                    c["size"].toArray().at(0).toInt() > window["size"].toArray().at(0).toInt())
                    window = c.toObject();
            if (window.isEmpty()) return then({});
            runProgram(
                hyprctl, {QStringLiteral("monitors"), QStringLiteral("-j")},
                [=](const Result &monitors) {
                    QJsonObject found = window;
                    found["scale"] = 1.0;
                    for (const QJsonValue &m : QJsonDocument::fromJson(monitors.out.toUtf8()).array())
                        if (m["id"].toInt() == window["monitor"].toInt() && m["scale"].toDouble() > 0)
                            found["scale"] = m["scale"];
                    then(found);
                },
                5000);
        },
        5000);
}

// Hyprland with a Lua config takes `lua`, others the older `words`. `then` is always called
void dispatch(const QString &lua, const QStringList &words, const std::function<void()> &then) {
    const QString hyprctl = systemTool(QStringLiteral("hyprctl"));
    runProgram(
        hyprctl, {QStringLiteral("dispatch"), lua},
        [=](const Result &first) {
            if (first.out.trimmed() == QLatin1String("ok") || words.isEmpty()) return then();
            runProgram(
                hyprctl, QStringList{QStringLiteral("dispatch")} + words, [then](const Result &) { then(); }, 5000);
        },
        5000);
}

// A tiled window keeps its tile whatever the machine asks for, so it is made to float first (or put back)
void floatWindow(const QJsonObject &window, bool on, const std::function<void()> &then) {
    if (window.isEmpty() || window["floating"].toBool() == on) return then();
    const QString address = window["address"].toString();
    dispatch(QStringLiteral("hl.dsp.window.float({ action = \"%1\", window = \"address:%2\" })")
                 .arg(on ? QStringLiteral("on") : QStringLiteral("off"), address),
             {on ? QStringLiteral("setfloating") : QStringLiteral("settiled"), QStringLiteral("address:") + address},
             then);
}

// Some systems round the width; a scaled screen rounds both
bool isClose(int width, int height, const QJsonObject &m) {
    constexpr int CLOSE = 16;
    return std::abs(m["width"].toInt() - width) <= CLOSE && std::abs(m["height"].toInt() - height) <= CLOSE;
}

void keptItsSize(const QJsonObject &m, const Done &done) {
    done(fail(QStringLiteral("it kept its size (%1 x %2). Its Guest Additions may be missing or still starting, or "
                             "the size doesn't fit on this screen.")
                  .arg(m["width"].toInt())
                  .arg(m["height"].toInt())));
}

// On Hyprland the window gets the size, and the machine follows its window. VirtualBox puts the old size back once, 0.4
// s after a change, and takes a second request that comes right after that (between 0.4 and 0.8 s, measured
// with 7.2.22). `bars` is the height of the window's menu and status bar in the screen's own pixels, measured after the
// first try.
void fitWindow(const QString &id, const QJsonObject &window, int width, int height, int bars, int tries,
               const Done &done) {
    constexpr int AGAIN_MS = 500, STAYS_MS = 900;
    const double scale = window["scale"].toDouble();
    const int w = qRound(width / scale), h = qRound((height + bars) / scale);
    const QString address = QStringLiteral("address:") + window["address"].toString();
    const auto resize = [=](const std::function<void()> &then) {
        dispatch(QStringLiteral("hl.dsp.window.resize({ x = %1, y = %2, relative = false, window = \"%3\" })")
                     .arg(w)
                     .arg(h)
                     .arg(address),
                 {QStringLiteral("resizewindowpixel"), QStringLiteral("exact %1 %2,%3").arg(w).arg(h).arg(address)},
                 then);
    };
    const auto later = [](int ms, const std::function<void()> &then) {
        QTimer::singleShot(ms, QCoreApplication::instance(), then);
    };
    const auto check = [=] {
        showMachine(id, [=](const Result &r, const Values &v) {
            if (!r.ok()) return done(fail(r.error()));
            const QJsonObject now = machine(id, v);
            if (isClose(width, height, now))
                return dispatch(QStringLiteral("hl.dsp.window.center({ window = \"%1\" })").arg(address), {},
                                [done] { finish(done, QString()); });
            if (tries <= 1) return keptItsSize(now, done);
            // It followed, but for bars of another height (another theme or font)?
            const bool followed = std::abs(now["width"].toInt() - width) <= 16;
            const int measured = qRound(h * scale) - now["height"].toInt();
            fitWindow(id, window, width, height, followed && measured > 0 && measured < 200 ? measured : bars,
                      tries - 1, done);
        });
    };
    resize([=] { later(AGAIN_MS, [=] { resize([=] { later(STAYS_MS, check); }); }); });
}

void askSize(const QString &id, int width, int height, int tries, const Done &done);

// Looks up to `looks` times whether the machine has the size, then asks for it again
void awaitSize(const QString &id, int width, int height, int looks, int tries, const Done &done) {
    constexpr int LOOK_MS = 500;
    QTimer::singleShot(LOOK_MS, QCoreApplication::instance(), [=] {
        showMachine(id, [=](const Result &r, const Values &v) {
            if (!r.ok()) return done(fail(r.error()));
            const QJsonObject now = machine(id, v);
            if (isClose(width, height, now)) return done(ok(QJsonObject{{"ok", true}}));
            if (looks > 1) return awaitSize(id, width, height, looks - 1, tries, done);
            if (tries > 1) return askSize(id, width, height, tries - 1, done);
            keptItsSize(now, done);
        });
    });
}

// Elsewhere the machine is asked, and its window follows
void askSize(const QString &id, int width, int height, int tries, const Done &done) {
    run({QStringLiteral("controlvm"), id, QStringLiteral("setvideomodehint"), QString::number(width),
         QString::number(height), QStringLiteral("32")},
        [=](const Result &r) {
            if (!r.ok()) return done(fail(r.error()));
            awaitSize(id, width, height, 3, tries, done);
        });
}

// ---- what can be asked of one machine

void start(const QString &id, const QString &state, const Values &v, const QJsonObject &body, const Done &done) {
    if (state == QLatin1String("running") || state == QLatin1String("paused"))
        throw Refusal{QStringLiteral("it is running already")};
    QString frontend = body.contains(QStringLiteral("frontend"))
                           ? choice(body, QStringLiteral("frontend"), FRONTENDS, QStringLiteral("the window"))
                           : v.value(QStringLiteral("defaultfrontend"));
    if (!FRONTENDS.contains(frontend)) frontend = FRONTENDS.contains(g_facts.frontend) ? g_facts.frontend : SEPARATE;
    if (frontend != QLatin1String("headless") && !hasSession())
        throw Refusal{QStringLiteral("no logged-in desktop session")};
    if (!driverLoaded())
        throw Refusal{QStringLiteral("VirtualBox's kernel module isn't loaded: use Repair VirtualBox first")};
    run(
        {QStringLiteral("startvm"), id, QStringLiteral("--type"), frontend},
        [done](const Result &r) { finish(done, r); }, 180000);
}

void changeSettings(const QString &id, const QString &state, const Values &v, const QJsonObject &body,
                    const Done &done) {
    QStringList modify{QStringLiteral("modifyvm"), id};
    QList<QStringList> live, commands;
    const auto set = [&](const char *option, const QString &value) { modify << QLatin1String(option) << value; };
    const bool on = state == QLatin1String("running") || state == QLatin1String("paused");
    static const QStringList known{
        QStringLiteral("name"),     QStringLiteral("memory"),    QStringLiteral("cpus"),
        QStringLiteral("vram"),     QStringLiteral("audio"),     QStringLiteral("network"),
        QStringLiteral("adapter"),  QStringLiteral("graphics"),  QStringLiteral("accelerate3d"),
        QStringLiteral("frontend"), QStringLiteral("clipboard"), QStringLiteral("draganddrop"),
        QStringLiteral("disc"),     QStringLiteral("disk_gb")};
    if (body.isEmpty()) throw Refusal{QStringLiteral("nothing to change")};
    for (const QString &key : body.keys())
        if (!known.contains(key)) throw Refusal{QStringLiteral("unknown setting: %1").arg(key)};
    const auto has = [&](const char *key) { return body.contains(QLatin1String(key)); };

    if (has("name")) set("--name", machineName(body["name"]));
    if (has("memory"))
        set("--memory", QString::number(number(body, QStringLiteral("memory"), 128,
                                               memoryMb(QStringLiteral("MemTotal")), QStringLiteral("memory (MB)"))));
    if (has("cpus"))
        set("--cpus",
            QString::number(number(body, QStringLiteral("cpus"), 1, threads(), QStringLiteral("processors"))));
    if (has("vram"))
        set("--vram",
            QString::number(number(body, QStringLiteral("vram"), 1, 256, QStringLiteral("video memory (MB)"))));
    if (has("audio")) {
        set("--audio-driver", choice(body, QStringLiteral("audio"), AUDIO, QStringLiteral("sound")));
        set("--audio-enabled", QStringLiteral("on"));
        set("--audio-out", QStringLiteral("on"));
    }
    if (has("network")) {
        const QString network = choice(body, QStringLiteral("network"), NETWORKS, QStringLiteral("network"));
        QString adapter = body["adapter"].toString();
        if (adapter.isEmpty()) adapter = g_facts.adapter;
        if (network == QLatin1String("bridged")) {
            if (!g_facts.adapters.contains(adapter))
                throw Refusal{QStringLiteral("there is no network card to bridge to: choose NAT")};
            set("--bridge-adapter1", adapter);
        }
        set("--nic1", network);
    } else if (has("adapter"))
        throw Refusal{QStringLiteral("a network card goes with the bridged network")};
    if (has("graphics"))
        set("--graphicscontroller", choice(body, QStringLiteral("graphics"), GRAPHICS, QStringLiteral("graphics")));
    if (has("accelerate3d")) {
        if (!body["accelerate3d"].isBool()) throw Refusal{QStringLiteral("accelerate3d must be true or false")};
        set("--accelerate-3d", body["accelerate3d"].toBool() ? QStringLiteral("on") : QStringLiteral("off"));
    }
    if (has("frontend"))
        set("--default-frontend", choice(body, QStringLiteral("frontend"), FRONTENDS, QStringLiteral("the window")));
    // These two, and the disc, can change while it runs
    if (has("clipboard")) {
        const QString mode = choice(body, QStringLiteral("clipboard"), SHARING, QStringLiteral("clipboard"));
        if (on)
            live << QStringList{QStringLiteral("controlvm"), id, QStringLiteral("clipboard"), QStringLiteral("mode"),
                                mode};
        else
            set("--clipboard-mode", mode);
    }
    if (has("draganddrop")) {
        const QString mode = choice(body, QStringLiteral("draganddrop"), SHARING, QStringLiteral("drag and drop"));
        if (on)
            live << QStringList{QStringLiteral("controlvm"), id, QStringLiteral("draganddrop"), mode};
        else
            set("--drag-and-drop", mode);
    }
    if (has("disc")) {
        const QString path = body["disc"].toString();
        const Drive disc = drive(v, true);
        if (disc.controller.isEmpty()) throw Refusal{QStringLiteral("this machine has no disc drive")};
        if (!path.isEmpty() &&
            (!path.startsWith(QLatin1Char('/')) || !path.endsWith(QLatin1String(".iso"), Qt::CaseInsensitive) ||
             !QFileInfo(path).isFile()))
            throw Refusal{QStringLiteral("there is no .iso file at %1").arg(path)};
        live << QStringList{QStringLiteral("storageattach"), id,
                            QStringLiteral("--storagectl"),  disc.controller,
                            QStringLiteral("--port"),        disc.port,
                            QStringLiteral("--device"),      disc.device,
                            QStringLiteral("--type"),        QStringLiteral("dvddrive"),
                            QStringLiteral("--medium"),      path.isEmpty() ? QStringLiteral("emptydrive") : path,
                            QStringLiteral("--forceunmount")};
    }
    const bool needsOff = modify.size() > 2 || has("disk_gb");
    if (needsOff && state == QLatin1String("saved"))
        throw Refusal{QStringLiteral(
            "it is saved in the middle of its work: shut it down properly or forget the saved state first")};
    if (needsOff && !isOff(state)) throw Refusal{QStringLiteral("shut it down first")};
    if (modify.size() > 2) commands << modify;
    commands += live;
    if (!has("disk_gb")) {
        runAll(commands, [done](const QString &error) { finish(done, error); });
        return;
    }
    const int size = number(body, QStringLiteral("disk_gb"), 1, 4096, QStringLiteral("the disk (GB)"));
    const Drive disk = drive(v, false);
    if (disk.controller.isEmpty()) throw Refusal{QStringLiteral("this machine has no disk")};
    if (v.contains(QStringLiteral("SnapshotName")))
        throw Refusal{QStringLiteral("a disk with snapshots can't grow: delete the snapshots first")};
    run({QStringLiteral("showmediuminfo"), QStringLiteral("disk"), disk.medium}, [=](const Result &r) {
        static const QRegularExpression capacity(QStringLiteral("Capacity:\\s+(\\d+) MBytes"));
        const int now = capacity.match(r.out).captured(1).toInt();
        if (!r.ok() || !now) return finish(done, r.ok() ? QStringLiteral("could not read the disk's size") : r.error());
        if (size * 1024 < now)
            return finish(done, QStringLiteral("a disk can only grow, and it has %1 GB").arg(now / 1024));
        QList<QStringList> all = commands;
        if (size * 1024 > now)
            all << QStringList{QStringLiteral("modifymedium"), QStringLiteral("disk"), disk.medium,
                               QStringLiteral("--resize"), QString::number(size * 1024)};
        runAll(all, [done](const QString &error) { finish(done, error); });
    });
}

void act(const QString &id, const QString &what, const QJsonObject &body, const Values &v, const Done &done) {
    const QString state = v.value(QStringLiteral("VMState"));
    const bool on = state == QLatin1String("running") || state == QLatin1String("paused");
    const auto needsOn = [&] {
        if (!on) throw Refusal{QStringLiteral("it isn't running")};
    };
    const auto needsRunning = [&] {
        if (state != QLatin1String("running")) throw Refusal{QStringLiteral("it isn't running")};
    };
    const auto control = [&](const QStringList &words) {
        run(QStringList{QStringLiteral("controlvm"), id} + words, [done](const Result &r) { finish(done, r); }, 180000);
    };
    if (what == QLatin1String("start")) return start(id, state, v, body, done);
    if (what == QLatin1String("settings")) return changeSettings(id, state, v, body, done);
    if (what == QLatin1String("window")) {
        needsOn();
        if (windowOf(id)) throw Refusal{QStringLiteral("its window is open already")};
        if (!hasSession()) throw Refusal{QStringLiteral("no logged-in desktop session")};
        return run({QStringLiteral("startvm"), id, QStringLiteral("--type"), SEPARATE},
                   [done](const Result &r) { finish(done, r); });
    }
    if (what == QLatin1String("shutdown")) {
        needsRunning();
        // The system's own shutdown through Guest Additions; without them, the power button
        const QStringList button{QStringLiteral("controlvm"), id, QStringLiteral("acpipowerbutton")};
        if (v.value(QStringLiteral("GuestAdditionsRunLevel")).toInt() < 2)
            return run(button, [done](const Result &r) { finish(done, r); });
        return run({QStringLiteral("controlvm"), id, QStringLiteral("shutdown")}, [=](const Result &r) {
            if (r.ok()) return finish(done, r);
            run(button, [done](const Result &b) { finish(done, b); });
        });
    }
    if (what == QLatin1String("poweroff")) {
        if (state == QLatin1String("saved"))
            return run({QStringLiteral("discardstate"), id}, [done](const Result &r) { finish(done, r); });
        needsOn();
        return control({QStringLiteral("poweroff")});
    }
    if (what == QLatin1String("reset")) {
        needsRunning();
        return control({QStringLiteral("reset")});
    }
    if (what == QLatin1String("pause")) {
        needsRunning();
        return control({QStringLiteral("pause")});
    }
    if (what == QLatin1String("resume")) {
        if (state != QLatin1String("paused")) throw Refusal{QStringLiteral("it isn't paused")};
        return control({QStringLiteral("resume")});
    }
    if (what == QLatin1String("save")) {
        needsOn();
        return control({QStringLiteral("savestate")});
    }
    if (what == QLatin1String("screen")) {
        needsRunning();
        if (body["fill"].toBool())
            return hyprlandWindow(id, [done](const QJsonObject &window) {
                floatWindow(window, false, [done] { finish(done, QString()); });
            });
        const int width = number(body, QStringLiteral("width"), 640, 7680, QStringLiteral("the width"));
        const int height = number(body, QStringLiteral("height"), 480, 4320, QStringLiteral("the height"));
        return hyprlandWindow(id, [=](const QJsonObject &window) {
            constexpr int BARS = 40, TRIES = 3;
            if (window.isEmpty()) return askSize(id, width, height, 3, done);
            floatWindow(window, true, [=] { fitWindow(id, window, width, height, BARS, TRIES, done); });
        });
    }
    if (what == QLatin1String("zoom")) {
        const int percent = number(body, QStringLiteral("percent"), 50, 300, QStringLiteral("the zoom (%)"));
        // VirtualBox leaves the key out at 100%
        QStringList words{QStringLiteral("setextradata"), id, QStringLiteral("GUI/ScaleFactor")};
        if (percent != 100) words << QString::number(percent / 100.0);
        return run(words, [done](const Result &r) { finish(done, r); });
    }
    if (what == QLatin1String("snapshot")) {
        const QString name = body["name"].toString().trimmed();
        if (name.isEmpty() || name.size() > 80 || name.startsWith(QLatin1Char('-')))
            throw Refusal{QStringLiteral("give the snapshot a name")};
        QStringList words{QStringLiteral("snapshot"), id, QStringLiteral("take"), name};
        if (state == QLatin1String("running")) words << QStringLiteral("--live");
        return run(words, [done](const Result &r) { finish(done, r); }, 600000);
    }
    if (what == QLatin1String("restore") || what == QLatin1String("forget")) {
        const QString snapshot = body["snapshot"].toString();
        bool there = false;
        for (const QJsonValue &s : snapshots(v))
            there = there || (s.toObject()["id"].toString() == snapshot && !snapshot.isEmpty());
        if (!there) throw Refusal{QStringLiteral("there is no such snapshot")};
        const bool restore = what == QLatin1String("restore");
        if (restore && !isOff(state) && state != QLatin1String("saved"))
            throw Refusal{QStringLiteral("shut it down first")};
        return run(
            {QStringLiteral("snapshot"), id, restore ? QStringLiteral("restore") : QStringLiteral("delete"), snapshot},
            [done](const Result &r) { finish(done, r); }, 3600000);
    }
    if (what == QLatin1String("delete")) {
        if (!isOff(state) && state != QLatin1String("saved")) throw Refusal{QStringLiteral("shut it down first")};
        // The page sends the name back, so a list that changed meanwhile can't delete another machine
        if (body["name"].toString() != v.value(QStringLiteral("name")))
            throw Refusal{QStringLiteral("the name doesn't match")};
        return run(
            {QStringLiteral("unregistervm"), id, QStringLiteral("--delete")},
            [done](const Result &r) { finish(done, r); }, 600000);
    }
    done(fail(QStringLiteral("not found"), 404));
}

void details(const QString &id, const Values &v, const Done &done) {
    run({QStringLiteral("getextradata"), id, QStringLiteral("GUI/ScaleFactor")}, [=](const Result &zoom) {
        static const QRegularExpression value(QStringLiteral("(?:^|\\n)Value: ([0-9.]+)"));
        const double factor = value.match(zoom.out).captured(1).toDouble();
        const int percent = factor > 0 ? qRound(factor * 100) : 100;
        run({QStringLiteral("showmediuminfo"), QStringLiteral("disk"), drive(v, false).medium}, [=](const Result &r) {
            static const QRegularExpression capacity(QStringLiteral("Capacity:\\s+(\\d+) MBytes"));
            const auto m = capacity.match(r.out);
            done(ok(QJsonObject{{"zoom", percent},
                                {"disk_gb", m.hasMatch() ? QJsonValue(m.captured(1).toInt() / 1024) : QJsonValue()}}));
        });
    });
}

} // namespace

bool busy() { return jobRunning(); }

// GET /vms, GET /vms/<id>, POST /vms/create|stop|setup|protect|manager, POST /vms/<id>/<what>
bool handle(const QString &method, const QStringList &seg, const QJsonValue &rawBody, const Done &done) {
    const QJsonObject body = rawBody.toObject();
    const qsizetype n = seg.size(); // "", "vms", ...
    const bool get = method == QLatin1String("GET"), post = method == QLatin1String("POST");
    const auto refuse = [&done](const QString &message, int status) {
        done(fail(message, status));
        return true;
    };
    static const QRegularExpression uuid(QStringLiteral("^[0-9a-f]{8}(-[0-9a-f]{4}){3}-[0-9a-f]{12}$"));
    try {
        if (n == 2) {
            if (!get) return refuse(QStringLiteral("method not allowed"), 405);
            status(done);
            return true;
        }
        const QString what = seg[2];
        if (n > 4 || (n == 4 && !uuid.match(what).hasMatch())) return refuse(QStringLiteral("not found"), 404);
        const bool one = uuid.match(what).hasMatch();
        static const QStringList routes{QStringLiteral("create"), QStringLiteral("stop"), QStringLiteral("setup"),
                                        QStringLiteral("protect"), QStringLiteral("manager")};
        if (!one && !routes.contains(what)) return refuse(QStringLiteral("not found"), 404);
        if (one && n == 3 ? !get : !post) return refuse(QStringLiteral("method not allowed"), 405);
        if (what == QLatin1String("setup")) {
            const QString command = installCommand();
            if (command.isEmpty())
                throw Refusal{
                    QStringLiteral("this distribution's packages don't have VirtualBox: get it from virtualbox.org")};
            g_setup.start(command);
            g_facts.at = 0;
            done(ok(QJsonObject{{"ok", true}}));
            return true;
        }
        if (what == QLatin1String("stop")) {
            stopJob();
            done(ok(QJsonObject{{"ok", true}}));
            return true;
        }
        if (program().isEmpty()) throw Refusal{QStringLiteral("VirtualBox isn't installed")};
        if (what == QLatin1String("manager")) {
            const QString manager = systemTool(QStringLiteral("VirtualBox"));
            if (manager.isEmpty()) throw Refusal{QStringLiteral("VirtualBox's own window isn't installed")};
            openApp(QStringLiteral("VirtualBox"), manager);
            done(ok(QJsonObject{{"ok", true}}));
            return true;
        }
        if (what == QLatin1String("protect")) {
            if (!body["on"].isBool()) throw Refusal{QStringLiteral("on must be true or false")};
            const QString frontend = body["on"].toBool() ? SEPARATE : QStringLiteral("default");
            run({QStringLiteral("setproperty"), QStringLiteral("defaultfrontend"), frontend}, [done](const Result &r) {
                g_facts.at = 0;
                finish(done, r);
            });
            return true;
        }
        if (what == QLatin1String("create")) {
            QJsonObject wanted = body;
            if (wanted["network"].toString() == QLatin1String("bridged") &&
                !g_facts.adapters.contains(wanted["adapter"]))
                wanted["adapter"] = g_facts.adapter;
            create(wanted, threads(), memoryMb(QStringLiteral("MemTotal")));
            done(ok(job()));
            return true;
        }
        const QString action = n == 4 ? seg[3] : QString();
        facts([=] {
            showMachine(what, [=](const Result &r, const Values &v) {
                try {
                    if (!r.ok()) return done(fail(QStringLiteral("there is no such machine"), 404));
                    if (action.isEmpty()) return details(what, v, done);
                    act(what, action, body, v, done);
                } catch (const Refusal &e) {
                    done(fail(e.message));
                }
            });
        });
    } catch (const Refusal &e) {
        done(fail(e.message));
    }
    return true;
}

} // namespace usertools::vms
