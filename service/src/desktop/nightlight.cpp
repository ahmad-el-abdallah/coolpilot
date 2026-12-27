#include "desktop/nightlight.h"

#include "base/config.h"
#include "base/failure.h"
#include "base/jsonutil.h"
#include "base/pyformat.h"
#include "base/tools.h"
#include "desktop/markedblock.h"
#include "desktop/session.h"
#include "desktop/userfiles.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QRegularExpression>
#include <QThread>
#include <QTime>

#include <algorithm>

namespace nightLight {

namespace {

const QStringList MODES{"off", "permanent", "schedule"};
const int MIN_TEMP = 1000, MAX_TEMP = 6500;
const markedBlock::Markers CONF_BLOCK{
    QStringLiteral("# BEGIN COOLPILOT NIGHTLIGHT (managed by CoolPilot - edits only this block) #"),
    QStringLiteral("# END COOLPILOT NIGHTLIGHT #")};
const markedBlock::Markers AUTOSTART_BLOCK{
    QStringLiteral("-- BEGIN COOLPILOT NIGHTLIGHT (managed by CoolPilot - edits only this block) --"),
    QStringLiteral("-- END COOLPILOT NIGHTLIGHT --")};
const int RETRY_ATTEMPTS = 10, RETRY_DELAY_MS = 200;
const int KILL_WAIT_ATTEMPTS = 20, KILL_WAIT_DELAY_MS = 100;

QJsonObject defaults() {
    return {{"mode", "off"},       {"permanent_temp", 4000}, {"day_temp", 6500},
            {"day_time", "07:00"}, {"night_temp", 4000},     {"night_time", "20:00"}};
}

QJsonObject saved() { return config::get()["nightlight"].toObject(); }

bool isTime(const QJsonValue &v) {
    static const QRegularExpression time(QStringLiteral("^([01]\\d|2[0-3]):[0-5]\\d$"));
    return v.isString() && time.match(v.toString()).hasMatch();
}

// The checks, in the order the messages depend on: the mode, the three temperatures, the two times, then that a
// schedule has two different times
void validate(const QString &mode, const QJsonObject &cfg) {
    if (!MODES.contains(mode)) throw Failure{QStringLiteral("mode must be one of ('off', 'permanent', 'schedule')")};
    for (const char *k : {"permanent_temp", "day_temp", "night_temp"}) {
        qint64 t = 0;
        if (!py::wholeNumber(cfg[QLatin1String(k)], &t) || t < MIN_TEMP || t > MAX_TEMP)
            throw Failure{
                QStringLiteral("%1 must be between %2 and %3").arg(QLatin1String(k)).arg(MIN_TEMP).arg(MAX_TEMP)};
    }
    for (const char *k : {"day_time", "night_time"})
        if (!isTime(cfg[QLatin1String(k)])) throw Failure{QStringLiteral("%1 must be HH:MM").arg(QLatin1String(k))};
    if (mode == QLatin1String("schedule") && cfg["day_time"] == cfg["night_time"])
        throw Failure{QStringLiteral("day and night times can't be the same")};
}

QString confPath(uint uid) { return QDir(session::home(uid)).filePath(QStringLiteral(".config/hypr/hyprsunset.conf")); }
QString autostartPath(uint uid) {
    return QDir(session::home(uid)).filePath(QStringLiteral(".config/hypr/autostart.lua"));
}

bool daemonRunning(uint uid) {
    return tools::status(
               QStringLiteral("pgrep"),
               {QStringLiteral("-u"), QString::number(uid), QStringLiteral("-x"), QStringLiteral("hyprsunset")},
               3000) == 0;
}

std::optional<qint64> queryTemp(uint uid, const QString &rundir) {
    const auto r = session::hyprctl(uid, rundir, {QStringLiteral("hyprsunset"), QStringLiteral("temperature")});
    if (!r || r->exitCode != 0) return std::nullopt;
    static const QRegularExpression digits(QStringLiteral("\\d+"));
    const auto m = digits.match(r->out);
    return m.hasMatch() ? std::optional<qint64>(m.captured(0).toLongLong()) : std::nullopt;
}

// Until it sticks: a freshly started daemon applies its own config-file default shortly after boot, which can override
// a value set right after starting it (confirmed in Omarchy's own toggle script). Blocks the one thread for up to 2 s.
bool push(uint uid, const QString &rundir, std::optional<qint64> target) {
    for (int i = 0; i < RETRY_ATTEMPTS; ++i) {
        if (!target) {
            const auto r = session::hyprctl(uid, rundir, {QStringLiteral("hyprsunset"), QStringLiteral("identity")});
            if (r && r->exitCode == 0) return true;
        } else {
            session::hyprctl(uid, rundir,
                             {QStringLiteral("hyprsunset"), QStringLiteral("temperature"), QString::number(*target)});
            if (queryTemp(uid, rundir) == target) return true;
        }
        QThread::msleep(RETRY_DELAY_MS);
    }
    return false;
}

void ensureDaemon(uint uid, const QString &rundir) {
    if (daemonRunning(uid)) return;
    const auto sig = session::hyprSignature(rundir);
    const QString wl = session::waylandSocket(rundir);
    if (!sig || wl.isEmpty()) return;
    session::startAsUser(
        uid, rundir,
        {QStringLiteral("setsid"), QStringLiteral("uwsm-app"), QStringLiteral("--"), QStringLiteral("hyprsunset")},
        {QStringLiteral("HYPRLAND_INSTANCE_SIGNATURE=") + *sig, QStringLiteral("WAYLAND_DISPLAY=") + wl});
}

void killDaemon(uint uid) {
    tools::status(QStringLiteral("pkill"),
                  {QStringLiteral("-u"), QString::number(uid), QStringLiteral("-x"), QStringLiteral("hyprsunset")},
                  3000);
    for (int i = 0; i < KILL_WAIT_ATTEMPTS; ++i) {
        if (!daemonRunning(uid)) return;
        QThread::msleep(KILL_WAIT_DELAY_MS);
    }
}

// (time, temperature) of the day and the night slot, the earlier time first (by the time as text, then by the
// temperature)
QList<QPair<QString, qint64>> orderedSlots(const QJsonObject &cfg) {
    QList<QPair<QString, qint64>> s{{cfg["day_time"].toString(), cfg["day_temp"].toInteger()},
                                    {cfg["night_time"].toString(), cfg["night_temp"].toInteger()}};
    std::sort(s.begin(), s.end(), [](const auto &a, const auto &b) {
        return a.first != b.first ? a.first < b.first : a.second < b.second;
    });
    return s;
}

QString confBody(const QJsonObject &cfg) {
    const QString mode = cfg["mode"].toString();
    auto profile = [](const QString &time, const QString &what) {
        return QStringLiteral("profile {\n    time = %1\n    %2\n}\n").arg(time, what);
    };
    if (mode == QLatin1String("permanent"))
        return profile(QStringLiteral("00:00"), QStringLiteral("temperature = %1").arg(py::str(cfg["permanent_temp"])));
    if (mode == QLatin1String("schedule")) {
        QString out;
        for (const auto &s : orderedSlots(cfg))
            out += profile(s.first, QStringLiteral("temperature = %1").arg(s.second));
        return out;
    }
    return profile(QStringLiteral("00:00"), QStringLiteral("identity = true"));
}

// Comment out any profile{} block outside CoolPilot's own (Omarchy's unmodified default template is still loaded by
// hyprsunset and competes with the schedule otherwise). Idempotent: a commented block no longer starts with "profile".
QString neutralizeForeignProfiles(const QString &text) {
    static const QRegularExpression re(QStringLiteral("^([ \\t]*)profile[ \\t]*\\{[^{}]*\\}[ \\t]*\\n?"),
                                       QRegularExpression::MultilineOption);
    QString out;
    qsizetype last = 0;
    auto it = re.globalMatch(text);
    while (it.hasNext()) {
        const auto m = it.next();
        out += text.mid(last, m.capturedStart() - last);
        const QString indent = m.captured(1);
        QStringList lines = m.captured(0).split(QLatin1Char('\n'));
        if (!lines.isEmpty() && lines.last().isEmpty()) lines.removeLast(); // Python's splitlines
        for (const QString &ln : lines) out += QStringLiteral("%1# %2\n").arg(indent, ln.mid(indent.size()));
        last = m.capturedEnd();
    }
    return out + text.mid(last);
}

// Whether the file's content really changed: a running daemon reads it only at its own start, so it has to be restarted
// when it did
bool writeConf(uint uid, const QJsonObject &cfg) {
    const QString path = confPath(uid);
    const QString text = userFiles::read(path, uid).value_or(QString());
    const auto foreign = [&](const QString &part) {
        return cfg["mode"].toString() == QLatin1String("off") ? part : neutralizeForeignProfiles(part);
    };
    const auto around = markedBlock::around(text, CONF_BLOCK);
    const QString updated =
        around ? foreign(around->before) + markedBlock::make(CONF_BLOCK, confBody(cfg)) + foreign(around->after)
               : markedBlock::put(foreign(text), CONF_BLOCK, confBody(cfg));
    if (updated == text) return false;
    if (QFileInfo::exists(path)) userFiles::backUp(path, uid);
    userFiles::write(path, updated, uid);
    return true;
}

// hyprsunset starts with Hyprland by itself (Hyprland's own `o.launch_on_start`): nightlight enforce runs at boot,
// before any session exists
void writeAutostart(uint uid, bool enabled) {
    const QString path = autostartPath(uid);
    const QString text = userFiles::read(path, uid).value_or(QString());
    const QString updated =
        enabled ? markedBlock::put(text, AUTOSTART_BLOCK, QStringLiteral("o.launch_on_start(\"hyprsunset\")\n"))
                : markedBlock::replaceAll(text, AUTOSTART_BLOCK, QString());
    if (updated != text) userFiles::write(path, updated, uid);
}

std::optional<qint64> activeTarget(const QJsonObject &cfg) {
    const QString mode = cfg["mode"].toString();
    if (mode == QLatin1String("off")) return std::nullopt;
    if (mode == QLatin1String("permanent")) return cfg["permanent_temp"].toInteger();
    const QTime now = QTime::currentTime();
    const int nowMin = now.hour() * 60 + now.minute();
    const auto s = orderedSlots(cfg);
    auto minutes = [](const QString &t) { return t.left(2).toInt() * 60 + t.mid(3).toInt(); };
    qint64 active = s.last().second;
    for (const auto &slot : s)
        if (nowMin >= minutes(slot.first)) active = slot.second;
    return active;
}

// setMode() for a saved setup, with what came of it as a result line
QJsonObject apply(const QJsonObject &cfg, bool save) {
    if (!session::findHyprland()) return {{"nightlight", "skipped: no Hyprland session"}};
    try {
        setMode(cfg["mode"].toString(QStringLiteral("off")), cfg, save);
        return {{"nightlight", "ok"}};
    } catch (const Failure &e) {
        return {{"nightlight", QStringLiteral("error: %1").arg(e.message)}};
    }
}

bool isOff(const QJsonObject &cfg) { return cfg["mode"].toString(QStringLiteral("off")) == QLatin1String("off"); }

} // namespace

QJsonObject checkSaved(const QJsonValue &savedValue) {
    if (!savedValue.isObject()) throw Failure{QStringLiteral("the night light setup is malformed")};
    const QJsonObject in = savedValue.toObject(), def = defaults();
    QJsonObject cfg;
    for (auto it = def.begin(); it != def.end(); ++it)
        cfg[it.key()] = in.contains(it.key()) ? in[it.key()] : it.value();
    validate(cfg["mode"].isString() ? cfg["mode"].toString() : QStringLiteral("?"), cfg);
    return cfg;
}

QJsonObject describe() {
    const QJsonObject cfg = json::merged(defaults(), saved());
    const auto found = session::findHyprland();
    if (!found)
        return json::merged(
            {{"available", false}, {"daemon_running", false}, {"live_temp", QJsonValue(QJsonValue::Null)}}, cfg);
    const bool running = daemonRunning(found->first);
    const auto temp = running ? queryTemp(found->first, found->second) : std::nullopt;
    return json::merged({{"available", true}, {"daemon_running", running}, {"live_temp", json::orNull(temp)}}, cfg);
}

QJsonObject setMode(const QString &mode, const QJsonObject &over, bool save) {
    QJsonObject merged = json::merged(defaults(), saved());
    for (const char *k : {"permanent_temp", "day_temp", "day_time", "night_temp", "night_time"})
        if (over.contains(QLatin1String(k)) && !over[QLatin1String(k)].isNull())
            merged[QLatin1String(k)] = over[QLatin1String(k)];
    merged["mode"] = mode;
    validate(mode, merged);

    const auto found = session::findHyprland();
    if (!found) throw Failure{QStringLiteral("no Hyprland session found to apply this to")};
    const uint uid = found->first;
    const QString rundir = found->second;

    const bool wasRunning = daemonRunning(uid);
    const bool changed = writeConf(uid, merged);
    writeAutostart(uid, mode != QLatin1String("off"));
    if (save) config::update({{"nightlight", merged}});

    bool restarted = false;
    if (mode == QLatin1String("off")) {
        if (wasRunning) {
            push(uid, rundir, std::nullopt);
            killDaemon(uid);
        }
    } else {
        restarted = changed && wasRunning;
        if (restarted) killDaemon(uid);
        ensureDaemon(uid, rundir);
        push(uid, rundir, activeTarget(merged));
    }
    QJsonObject result = describe();
    result["restarted"] = restarted;
    return result;
}

QJsonObject enforce() {
    const QJsonObject cfg = saved();
    return isOff(cfg) ? QJsonObject() : apply(cfg, false);
}

QJsonObject restore(const QJsonObject &cfg) {
    const bool wasOff = isOff(saved());
    config::update({{"nightlight", cfg}});
    return wasOff && isOff(cfg) ? QJsonObject() : apply(cfg, true);
}

} // namespace nightLight
