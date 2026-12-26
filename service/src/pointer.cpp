#include "session.h"

#include "pyformat.h"
#include "tools.h"
#include "tuning.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <cerrno>
#include <cstring>
#include <pwd.h>
#include <unistd.h>

namespace userFiles {

// What Python raised as OSError: `message` is str(e) ("[Errno 13] Permission denied: '/path'"), `reason` is e.strerror
struct FileFailure : Failure {
    QString reason;
};
static FileFailure fileFailure(int err, const QString &path) {
    FileFailure f;
    f.reason = QString::fromLocal8Bit(std::strerror(err));
    f.message = QStringLiteral("[Errno %1] %2: %3").arg(err).arg(f.reason, py::repr(path));
    return f;
}

static void give(const QString &path, uint uid) {
    if (::geteuid() != 0) return;
    const passwd *pw = ::getpwuid(uid);
    if (!pw) return;
    // never through a link: it could point at a file that isn't the user's
    if (::lchown(QFile::encodeName(path).constData(), uid, pw->pw_gid) != 0) { /* best effort, as in Python */ }
}

void write(const QString &path, const QString &text, uint uid) {
    QStringList missing;
    QString folder = QFileInfo(path).absolutePath();
    while (!folder.isEmpty() && !QFileInfo::exists(folder)) {
        missing.append(folder);
        const QString up = QFileInfo(folder).absolutePath();
        if (up == folder) break;
        folder = up;
    }
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) throw fileFailure(EACCES, QFileInfo(path).absolutePath());
    for (auto it = missing.crbegin(); it != missing.crend(); ++it) give(*it, uid);
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) throw fileFailure(f.error() == QFileDevice::OpenError && !QFileInfo::exists(path) ? ENOENT : EACCES, path);
    f.write(text.toUtf8());
    f.close();
    give(path, uid);
}

QString backUp(const QString &path, uint uid) {
    const QString copy = QStringLiteral("%1.bak.%2").arg(path).arg(QDateTime::currentSecsSinceEpoch());
    QFile::remove(copy);
    if (!QFile::copy(path, copy)) throw fileFailure(EACCES, copy);
    give(copy, uid);
    return copy;
}

}  // namespace userFiles

namespace pointer {

namespace {

const QStringList KINDS{"touchpad", "mouse"};
const double MIN = -1.0, MAX = 1.0;
const QString HYPR_BEGIN = QStringLiteral("-- BEGIN COOLPILOT POINTER (managed by CoolPilot - edits only this block) --");
const QString HYPR_END = QStringLiteral("-- END COOLPILOT POINTER --");
const QString SWAY_BEGIN = QStringLiteral("# BEGIN COOLPILOT POINTER (managed by CoolPilot - edits only this block) #");
const QString SWAY_END = QStringLiteral("# END COOLPILOT POINTER #");
const QString X11_BEGIN = QStringLiteral("# BEGIN COOLPILOT POINTER (managed by CoolPilot - edits only this block) #");
const QString X11_END = QStringLiteral("# END COOLPILOT POINTER #");

struct Found {
    uint uid;
    QString rundir, name;
};

QString readFile(const QString &path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

bool procRunning(uint uid, const QString &name) {
    if (QStandardPaths::findExecutable(QStringLiteral("pgrep")).isEmpty()) return false;
    return tools::status(QStringLiteral("pgrep"), {QStringLiteral("-u"), QString::number(uid), QStringLiteral("-x"), name}, 3000) == 0;
}

bool onPath(const QString &name) { return !QStandardPaths::findExecutable(name).isEmpty(); }

QString kdeWriteTool() { return onPath(QStringLiteral("kwriteconfig6")) ? QStringLiteral("kwriteconfig6") : onPath(QStringLiteral("kwriteconfig5")) ? QStringLiteral("kwriteconfig5") : QString(); }
QString kdeReadTool() { return onPath(QStringLiteral("kreadconfig6")) ? QStringLiteral("kreadconfig6") : onPath(QStringLiteral("kreadconfig5")) ? QStringLiteral("kreadconfig5") : QString(); }

QString detect(uint uid, const QString &rundir) {
    if (session::hyprSignaturePublic(rundir)) return QStringLiteral("hyprland");
    if (procRunning(uid, QStringLiteral("sway"))) return QStringLiteral("sway");
    if (procRunning(uid, QStringLiteral("gnome-shell")) && onPath(QStringLiteral("gsettings"))) return QStringLiteral("gnome");
    if (procRunning(uid, QStringLiteral("plasmashell")) && !kdeWriteTool().isEmpty()) return QStringLiteral("kde");
    if ((procRunning(uid, QStringLiteral("Xorg")) || procRunning(uid, QStringLiteral("Xwayland"))) && onPath(QStringLiteral("xinput"))) return QStringLiteral("x11");
    return {};
}

std::optional<Found> findSession() {
    for (const auto &s : session::sessions()) {
        const QString name = detect(s.first, s.second);
        if (!name.isEmpty()) return Found{s.first, s.second, name};
    }
    return std::nullopt;
}

// Replace (or append) the text between two marker lines, leaving everything else as it is
void rewriteBlock(const QString &path, const QString &begin, const QString &end, const QString &body, uint uid) {
    QString text = readFile(path);
    const QString block = QStringLiteral("%1\n%2%3\n").arg(begin, body, end);
    const QRegularExpression pattern(QRegularExpression::escape(begin) + QStringLiteral(".*?") + QRegularExpression::escape(end) + QStringLiteral("\\n?"),
                                     QRegularExpression::DotMatchesEverythingOption);
    if (text.contains(pattern)) {
        QString out;
        int last = 0;
        auto it = pattern.globalMatch(text);
        while (it.hasNext()) {
            const auto m = it.next();
            out += text.mid(last, m.capturedStart() - last) + block;
            last = m.capturedEnd();
        }
        text = out + text.mid(last);
    } else {
        if (!text.isEmpty() && !text.endsWith(QLatin1Char('\n'))) text += QLatin1Char('\n');
        text += (text.isEmpty() ? QString() : QStringLiteral("\n")) + block;
    }
    userFiles::write(path, text, uid);
}

QString blockOf(const QString &text, const QString &begin, const QString &end, bool *found) {
    const QRegularExpression re(QRegularExpression::escape(begin) + QStringLiteral("(.*?)") + QRegularExpression::escape(end), QRegularExpression::DotMatchesEverythingOption);
    const auto m = re.match(text);
    *found = m.hasMatch();
    return m.hasMatch() ? m.captured(1) : QString();
}

// ---- Hyprland
QString hyprInputPath(uint uid) { return QDir(session::home(uid)).filePath(QStringLiteral(".config/hypr/input.lua")); }

QMap<QString, QString> hyprDevices(uint uid, const QString &rundir) {
    QMap<QString, QString> out;
    const auto r = session::hyprctl(uid, rundir, {QStringLiteral("-j"), QStringLiteral("devices")});
    if (!r || r->exitCode != 0) return out;
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(r->out.toUtf8(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) return out;
    for (const QJsonValue &m : doc.object()["mice"].toArray()) {
        const QString name = m.toObject()["name"].toString();
        const QString kind = name.toLower().contains(QStringLiteral("touchpad")) ? QStringLiteral("touchpad") : QStringLiteral("mouse");
        if (!out.contains(kind)) out.insert(kind, name);
    }
    return out;
}

// the saved block read back: (name, value) in file order
QList<QPair<QString, double>> hyprSaved(uint uid) {
    QList<QPair<QString, double>> out;
    bool found = false;
    const QString body = blockOf(readFile(hyprInputPath(uid)), HYPR_BEGIN, HYPR_END, &found);
    if (!found) return out;
    static const QRegularExpression re(QStringLiteral("name\\s*=\\s*\"([^\"]+)\"\\s*,\\s*sensitivity\\s*=\\s*(-?[\\d.]+)"));
    auto it = re.globalMatch(body);
    while (it.hasNext()) {
        const auto m = it.next();
        out.append({m.captured(1), m.captured(2).toDouble()});
    }
    return out;
}

// Python keeps a dict: a name seen again keeps its place and gets the new value
void put(QList<QPair<QString, double>> &list, const QString &name, double value) {
    for (auto &p : list)
        if (p.first == name) {
            p.second = value;
            return;
        }
    list.append({name, value});
}

std::optional<double> hyprGet(uint uid, const QString &rundir, const QString &kind) {
    const QString name = hyprDevices(uid, rundir).value(kind);
    if (!name.isEmpty())
        for (const auto &p : hyprSaved(uid))
            if (p.first == name) return p.second;
    const auto r = session::hyprctl(uid, rundir, {QStringLiteral("-j"), QStringLiteral("getoption"), QStringLiteral("input:sensitivity")});
    if (!r || r->exitCode != 0) return std::nullopt;
    const QJsonDocument doc = QJsonDocument::fromJson(r->out.toUtf8());
    if (!doc.isObject() || !doc.object().contains(QStringLiteral("float"))) return std::nullopt;
    const QJsonValue v = doc.object()["float"];
    return v.isDouble() ? std::optional<double>(v.toDouble()) : std::nullopt;
}

void hyprSet(uint uid, const QString &rundir, const QString &kind, double value) {
    const QString name = hyprDevices(uid, rundir).value(kind);
    if (name.isEmpty()) throw Failure{QStringLiteral("no %1 device found").arg(kind)};
    auto saved = hyprSaved(uid);
    put(saved, name, value);
    QString body;
    for (const auto &p : saved) body += QStringLiteral("hl.device({ name = \"%1\", sensitivity = %2 })\n").arg(p.first, py::floatRepr(p.second));
    rewriteBlock(hyprInputPath(uid), HYPR_BEGIN, HYPR_END, body, uid);
    const auto r = session::hyprctl(uid, rundir, {QStringLiteral("reload")});
    if (!r || r->exitCode != 0) throw Failure{QStringLiteral("saved, but Hyprland didn't reload - it will apply next login")};
}

// ---- Sway
QString swayConfigPath(uint uid) { return QDir(session::home(uid)).filePath(QStringLiteral(".config/sway/config")); }

QMap<QString, QString> swayInputs(uint uid, const QString &rundir) {
    QMap<QString, QString> out;
    const auto r = session::runAsUser(uid, rundir, {QStringLiteral("swaymsg"), QStringLiteral("-t"), QStringLiteral("get_inputs"), QStringLiteral("-r")});
    if (!r || r->exitCode != 0) return out;
    const QJsonDocument doc = QJsonDocument::fromJson(r->out.toUtf8());
    for (const QJsonValue &d : doc.array()) {
        const QString type = d.toObject()["type"].toString(), id = d.toObject()["identifier"].toString();
        const QString kind = type == QLatin1String("touchpad") ? QStringLiteral("touchpad") : type == QLatin1String("pointer") ? QStringLiteral("mouse") : QString();
        if (!kind.isEmpty() && !id.isEmpty() && !out.contains(kind)) out.insert(kind, id);
    }
    return out;
}

QList<QPair<QString, double>> swaySaved(uint uid) {
    QList<QPair<QString, double>> out;
    bool found = false;
    const QString body = blockOf(readFile(swayConfigPath(uid)), SWAY_BEGIN, SWAY_END, &found);
    if (!found) return out;
    static const QRegularExpression re(QStringLiteral("input\\s+\"([^\"]+)\"\\s*\\{[^}]*pointer_accel\\s+(-?[\\d.]+)"));
    auto it = re.globalMatch(body);
    while (it.hasNext()) {
        const auto m = it.next();
        out.append({m.captured(1), m.captured(2).toDouble()});
    }
    return out;
}

std::optional<double> swayGet(uint uid, const QString &rundir, const QString &kind) {
    const QString id = swayInputs(uid, rundir).value(kind);
    if (id.isEmpty()) return std::nullopt;
    for (const auto &p : swaySaved(uid))
        if (p.first == id) return p.second;
    return std::nullopt;
}

void swaySet(uint uid, const QString &rundir, const QString &kind, double value) {
    const QString id = swayInputs(uid, rundir).value(kind);
    if (id.isEmpty()) throw Failure{QStringLiteral("no %1 device found").arg(kind)};
    auto saved = swaySaved(uid);
    put(saved, id, value);
    QString body;
    for (const auto &p : saved) body += QStringLiteral("input \"%1\" {\n  pointer_accel %2\n  accel_profile flat\n}\n").arg(p.first, py::floatRepr(p.second));
    rewriteBlock(swayConfigPath(uid), SWAY_BEGIN, SWAY_END, body, uid);
    const auto r = session::runAsUser(uid, rundir, {QStringLiteral("swaymsg"), QStringLiteral("reload")});
    if (!r || r->exitCode != 0) throw Failure{QStringLiteral("saved, but sway didn't reload - it will apply next login")};
}

// ---- GNOME
QString gnomeSchema(const QString &kind) {
    return kind == QLatin1String("touchpad") ? QStringLiteral("org.gnome.desktop.peripherals.touchpad") : QStringLiteral("org.gnome.desktop.peripherals.mouse");
}

std::optional<double> number(const QString &text) {
    bool ok = false;
    const double d = text.trimmed().toDouble(&ok);
    return ok ? std::optional<double>(d) : std::nullopt;
}

std::optional<double> gnomeGet(uint uid, const QString &rundir, const QString &kind) {
    const auto r = session::runAsUser(uid, rundir, {QStringLiteral("gsettings"), QStringLiteral("get"), gnomeSchema(kind), QStringLiteral("speed")});
    return r && r->exitCode == 0 ? number(r->out) : std::nullopt;
}

void gnomeSet(uint uid, const QString &rundir, const QString &kind, double value) {
    const auto r = session::runAsUser(uid, rundir, {QStringLiteral("gsettings"), QStringLiteral("set"), gnomeSchema(kind), QStringLiteral("speed"), py::floatRepr(value)});
    if (!r || r->exitCode != 0) throw Failure{QStringLiteral("gsettings set failed")};
}

// ---- KDE
std::optional<double> kdeGet(uint uid, const QString &rundir, const QString &) {
    const QString tool = kdeReadTool();
    if (tool.isEmpty()) return std::nullopt;
    const auto r = session::runAsUser(uid, rundir, {tool, QStringLiteral("--file"), QStringLiteral("kcminputrc"), QStringLiteral("--group"), QStringLiteral("Mouse"), QStringLiteral("--key"), QStringLiteral("XLbInptAccelSpeed")});
    if (!r || r->exitCode != 0 || r->out.trimmed().isEmpty()) return std::nullopt;
    return number(r->out);
}

void kdeSet(uint uid, const QString &rundir, const QString &, double value) {
    const QString tool = kdeWriteTool();
    if (tool.isEmpty()) throw Failure{QStringLiteral("kwriteconfig not found")};
    const auto r = session::runAsUser(uid, rundir, {tool, QStringLiteral("--file"), QStringLiteral("kcminputrc"), QStringLiteral("--group"), QStringLiteral("Mouse"), QStringLiteral("--key"), QStringLiteral("XLbInptAccelSpeed"), py::floatRepr(value)});
    if (!r || r->exitCode != 0) throw Failure{QStringLiteral("kwriteconfig failed")};
    session::runAsUser(uid, rundir, {QStringLiteral("qdbus"), QStringLiteral("org.kde.KWin"), QStringLiteral("/KWin"), QStringLiteral("reconfigure")});
}

// ---- X11
QString x11Conf() {
    const QByteArray over = qgetenv("COOLPILOT_X11_CONF");
    return over.isEmpty() ? QStringLiteral("/etc/X11/xorg.conf.d/91-coolpilot-pointer.conf") : QString::fromLocal8Bit(over);
}

QString x11DeviceName(uint uid, const QString &rundir, const QString &kind) {
    const auto r = session::runAsUser(uid, rundir, {QStringLiteral("xinput"), QStringLiteral("list"), QStringLiteral("--name-only")});
    if (!r || r->exitCode != 0) return {};
    QStringList names;
    for (const QString &n : r->out.split(QLatin1Char('\n')))
        if (!n.trimmed().isEmpty()) names.append(n);
    for (const QString &n : names) {
        const QString low = n.toLower();
        if (kind == QLatin1String("touchpad") ? low.contains(QStringLiteral("touchpad"))
                                              : !low.contains(QStringLiteral("touchpad")) && !low.contains(QStringLiteral("keyboard")) && !low.contains(QStringLiteral("virtual")))
            return n;
    }
    return {};
}

std::optional<double> x11Get(uint uid, const QString &rundir, const QString &kind) {
    const QString name = x11DeviceName(uid, rundir, kind);
    if (name.isEmpty()) return std::nullopt;
    const auto r = session::runAsUser(uid, rundir, {QStringLiteral("xinput"), QStringLiteral("list-props"), name});
    if (!r || r->exitCode != 0) return std::nullopt;
    static const QRegularExpression re(QStringLiteral("libinput Accel Speed \\(\\d+\\):\\s*(-?[\\d.]+)"));
    const auto m = re.match(r->out);
    return m.hasMatch() ? number(m.captured(1)) : std::nullopt;
}

QList<QPair<QString, double>> x11Saved() {
    QList<QPair<QString, double>> out;
    bool found = false;
    const QString body = blockOf(readFile(x11Conf()), X11_BEGIN, X11_END, &found);
    if (!found) return out;
    static const QRegularExpression re(QStringLiteral("MatchProduct\\s+\"([^\"]+)\".*?Option\\s+\"AccelSpeed\"\\s+\"(-?[\\d.]+)\""), QRegularExpression::DotMatchesEverythingOption);
    auto it = re.globalMatch(body);
    while (it.hasNext()) {
        const auto m = it.next();
        out.append({m.captured(1), m.captured(2).toDouble()});
    }
    return out;
}

void x11Set(uint uid, const QString &rundir, const QString &kind, double value) {
    const QString name = x11DeviceName(uid, rundir, kind);
    if (name.isEmpty()) throw Failure{QStringLiteral("no %1 device found").arg(kind)};
    const auto r = session::runAsUser(uid, rundir, {QStringLiteral("xinput"), QStringLiteral("set-prop"), name, QStringLiteral("libinput Accel Speed"), py::floatRepr(value)});
    if (!r || r->exitCode != 0) throw Failure{QStringLiteral("xinput set-prop failed")};
    auto saved = x11Saved();
    put(saved, name, value);
    QString body;
    for (const auto &p : saved)
        body += QStringLiteral("Section \"InputClass\"\n  Identifier \"CoolPilot %1\"\n  MatchProduct \"%1\"\n  Driver \"libinput\"\n  Option \"AccelSpeed\" \"%2\"\nEndSection\n").arg(p.first, py::floatRepr(p.second));
    rewriteBlock(x11Conf(), X11_BEGIN, X11_END, body, 0);
}

std::optional<double> getValue(const Found &f, const QString &kind) {
    if (f.name == QLatin1String("hyprland")) return hyprGet(f.uid, f.rundir, kind);
    if (f.name == QLatin1String("sway")) return swayGet(f.uid, f.rundir, kind);
    if (f.name == QLatin1String("gnome")) return gnomeGet(f.uid, f.rundir, kind);
    if (f.name == QLatin1String("kde")) return kdeGet(f.uid, f.rundir, kind);
    return x11Get(f.uid, f.rundir, kind);
}

void setValue(const Found &f, const QString &kind, double v) {
    if (f.name == QLatin1String("hyprland")) hyprSet(f.uid, f.rundir, kind, v);
    else if (f.name == QLatin1String("sway")) swaySet(f.uid, f.rundir, kind, v);
    else if (f.name == QLatin1String("gnome")) gnomeSet(f.uid, f.rundir, kind, v);
    else if (f.name == QLatin1String("kde")) kdeSet(f.uid, f.rundir, kind, v);
    else x11Set(f.uid, f.rundir, kind, v);
}

}  // namespace

QJsonObject describe() {
    const auto found = findSession();
    auto entry = [](const std::optional<double> &v) {
        return QJsonObject{{"available", v.has_value()}, {"value", v ? QJsonValue(*v) : QJsonValue(QJsonValue::Null)}, {"min", MIN}, {"max", MAX}};
    };
    if (!found) return {{"desktop", QJsonValue(QJsonValue::Null)}, {"touchpad", entry(std::nullopt)}, {"mouse", entry(std::nullopt)}};
    QJsonObject out{{"desktop", found->name}};
    for (const QString &kind : KINDS) out[kind] = entry(getValue(*found, kind));
    return out;
}

QJsonObject set(const QString &kind, double value) {
    if (!KINDS.contains(kind)) throw Failure{QStringLiteral("unknown kind '%1'").arg(kind)};
    if (!(MIN <= value && value <= MAX)) throw Failure{QStringLiteral("sensitivity must be between %1 and %2").arg(py::floatRepr(MIN), py::floatRepr(MAX))};
    const auto found = findSession();
    if (!found) throw Failure{QStringLiteral("no desktop session found to apply this to")};
    try {
        setValue(*found, kind, value);
    } catch (const userFiles::FileFailure &e) {
        // a file that can't be written (Python's OSError); what the desktop says is already in the words the page shows
        throw Failure{QStringLiteral("%1: failed to apply (%2)").arg(kind, e.message)};
    }
    return describe();
}

QJsonObject inputLua() {
    const auto found = findSession();
    if (!found || found->name != QLatin1String("hyprland")) return {{"available", false}, {"content", QJsonValue(QJsonValue::Null)}, {"path", QJsonValue(QJsonValue::Null)}};
    const QString path = hyprInputPath(found->uid);
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {{"available", false}, {"content", QJsonValue(QJsonValue::Null)}, {"path", path}};
    return {{"available", true}, {"content", QString::fromUtf8(f.readAll())}, {"path", path}};
}

QJsonObject setInputLua(const QJsonValue &contentValue) {
    const auto found = findSession();
    if (!found || found->name != QLatin1String("hyprland")) throw Failure{QStringLiteral("no Hyprland session found to apply this to")};
    const QString content = py::str(contentValue);
    if (content.trimmed().isEmpty()) throw Failure{QStringLiteral("input.lua can't be empty")};
    const uint uid = found->uid;
    const QString rundir = found->rundir, path = hyprInputPath(uid);

    auto errors = [&]() {
        const auto r = session::hyprctl(uid, rundir, {QStringLiteral("configerrors")});
        return r && r->exitCode == 0 ? r->out.trimmed() : QString();
    };
    const QString before = errors();
    QString backup;
    try {
        if (QFileInfo::exists(path)) backup = userFiles::backUp(path, uid);
        userFiles::write(path, content, uid);
    } catch (const userFiles::FileFailure &e) {
        throw Failure{QStringLiteral("couldn't write input.lua (%1)").arg(e.reason)};
    }
    const auto r = session::hyprctl(uid, rundir, {QStringLiteral("reload")});
    QString after;
    if (r && r->exitCode == 0) after = errors();
    const QString newErrors = !after.isEmpty() && after != before ? after : QString();
    if (!r || r->exitCode != 0 || !newErrors.isEmpty()) {
        if (!backup.isEmpty()) {
            QFile::remove(path);
            QFile::copy(backup, path);
            session::hyprctl(uid, rundir, {QStringLiteral("reload")});
        }
        throw Failure{QStringLiteral("that input.lua has a problem, so it wasn't applied - your previous file was restored (%1)").arg(newErrors.isEmpty() ? QStringLiteral("Hyprland didn't reload") : newErrors)};
    }
    QJsonObject result = inputLua();
    result["backup"] = backup.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(backup);
    return result;
}

}  // namespace pointer
