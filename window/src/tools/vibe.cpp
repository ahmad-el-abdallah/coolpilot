// Set up, open and remove Vibe (a desktop app for code projects): a port of backend/coolpilot/vibe_app.py and routes/vibe_app.py.
//
// The installer is https://github.com/ahmad-el-abdallah/vibe (install.sh). It installs for one user and asks for a password only for system
// packages, so it is opened in a terminal. It reports through a status file (`running|ok|failed`) and a log in ~/.local/share/vibe/, which this
// only reads. GitHub sign-in belongs to `gh`: the page only learns the account's name, never a token or a repository.
// Runs in the window, as the user: no root, no runuser, no session lookup (the session is ours).
#include "usertools.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QCoreApplication>
#include <QProcess>
#include <QRegularExpression>
#include <QTimer>

#include <memory>

namespace usertools::vibe {
namespace {

const QString kSetupUrl = QStringLiteral("https://raw.githubusercontent.com/ahmad-el-abdallah/vibe/main/install.sh");
const QString kDefaultFolder = QStringLiteral("~/Vibe");
constexpr qint64 kStaleAfter = 2 * 3600;   // a "running" status this old is a leftover, not a live install
constexpr int kLogLines = 40;

struct FileManager { const char *command, *label; };
constexpr FileManager kFileManagers[] = {{"folio", "Folio"}, {"nautilus", "GNOME Files"}, {"dolphin", "Dolphin"}, {"nemo", "Nemo"},
                                         {"caja", "Caja"}, {"thunar", "Thunar"}, {"pcmanfm-qt", "PCManFM-Qt"}, {"pcmanfm", "PCManFM"}};

struct VibeError { QString message; };

QString inHome(const QString &rel) { return home() + QLatin1Char('/') + rel; }
QString dataFile(const QString &name) { return inHome(QStringLiteral(".local/share/vibe/") + name); }

QString shellQuote(const QString &s) {   // shlex.quote
    static const QRegularExpression safe(QStringLiteral("^[A-Za-z0-9@%+=:,./-]+$"));
    if (!s.isEmpty() && safe.match(s).hasMatch()) return s;
    QString q = s;
    q.replace(QLatin1Char('\''), QStringLiteral("'\"'\"'"));
    return QLatin1Char('\'') + q + QLatin1Char('\'');
}

QString tilde(const QString &path) {
    const QString h = home();
    return path == h || path.startsWith(h + QLatin1Char('/')) ? QLatin1Char('~') + path.mid(h.size()) : path;
}

QString fullPath(const QString &folder) {
    return folder == QLatin1String("~") || folder.startsWith(QLatin1String("~/")) ? home() + folder.mid(1) : folder;
}

// The installed command. Another program may be called `vibe`, so only what our installer listed counts.
QString installedApp() {
    const QStringList ours = readLines(dataFile(QStringLiteral("installed")));
    for (const char *name : {"vibe", "vibe-app"}) {
        const QString p = inHome(QStringLiteral(".local/bin/") + QLatin1String(name));
        if (ours.contains(p) && QFileInfo(p).isFile()) return p;
    }
    return {};
}

// Where Vibe puts clones: its own setting, else ~/Vibe
QString folder() {
    QFile f(inHome(QStringLiteral(".config/vibe/config.json")));
    if (f.open(QIODevice::ReadOnly)) {
        const QJsonValue v = QJsonDocument::fromJson(f.readAll()).object().value(QStringLiteral("folder"));
        if (v.isString() && !v.toString().isEmpty()) return v.toString();
    }
    return kDefaultFolder;
}

// Python's os.path.realpath for a path that may not exist: the existing part resolved, the rest as written
QString realPath(const QString &path) {
    QString existing = path, rest;
    while (!QFileInfo::exists(existing) && !QFileInfo(existing).isSymLink() && existing.contains(QLatin1Char('/')) && existing != QLatin1String("/")) {
        rest = existing.mid(existing.lastIndexOf(QLatin1Char('/'))) + rest;
        existing = existing.left(existing.lastIndexOf(QLatin1Char('/')));
        if (existing.isEmpty()) existing = QStringLiteral("/");
    }
    const QString resolved = QFileInfo(existing).canonicalFilePath();
    return (resolved.isEmpty() ? existing : resolved) + rest;
}

bool printable(const QString &s) {   // Python's str.isprintable: no control, format, surrogate, private, unassigned, line or paragraph separator, or space other than " "
    for (const QChar c : s) {
        if (c == QLatin1Char(' ')) continue;
        switch (c.category()) {
        case QChar::Other_Control: case QChar::Other_Format: case QChar::Other_Surrogate: case QChar::Other_PrivateUse: case QChar::Other_NotAssigned:
        case QChar::Separator_Line: case QChar::Separator_Paragraph: case QChar::Separator_Space:
            return false;
        default: break;
        }
    }
    return true;
}

QString normPath(const QString &path) {   // os.path.normpath for an absolute path with no ".." in it
    QStringList parts;
    for (const QString &p : path.split(QLatin1Char('/')))
        if (!p.isEmpty() && p != QLatin1String(".")) parts << p;
    return QLatin1Char('/') + parts.join(QLatin1Char('/'));
}

// The full path of a folder the page asked for. Only a folder inside the user's home is accepted.
QString checkFolder(const QJsonValue &given) {
    if (!given.isString() || given.toString().trimmed().isEmpty()) throw VibeError{QStringLiteral("give a folder, such as ~/Vibe")};
    const QString f = given.toString().trimmed();
    if (f.size() > 1000 || !printable(f)) throw VibeError{QStringLiteral("that folder name has characters that can't be used")};
    QString path = fullPath(f);
    if (!path.startsWith(QLatin1Char('/')) || path.split(QLatin1Char('/')).contains(QStringLiteral("..")))
        throw VibeError{QStringLiteral("write the whole path, such as ~/Vibe")};
    path = normPath(path);
    // also where links lead: ~/link may point outside the home folder
    const QString h = home();
    if (!path.startsWith(h + QLatin1Char('/')) || !realPath(path).startsWith(realPath(h) + QLatin1Char('/')))
        throw VibeError{QStringLiteral("the folder must be inside your home folder")};
    const QFileInfo info(path);
    if ((info.exists() || info.isSymLink()) && !info.isDir()) throw VibeError{QStringLiteral("%1 is a file, not a folder").arg(tilde(path))};
    return path;
}

// ---- the setup state ----

struct Launcher {
    bool finished = false;
    int code = 0;
};
std::shared_ptr<Launcher> g_launcher;   // the terminal's launcher, to notice one that failed to start

void writeStatus(const QString &state) { writeText(dataFile(QStringLiteral("setup.status")), state + QLatin1Char('\n')); }

QString setupState() {
    const QString path = dataFile(QStringLiteral("setup.status"));
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return QStringLiteral("idle");
    const QString state = QString::fromUtf8(f.read(20)).trimmed();
    const qint64 age = QFileInfo(path).lastModified().secsTo(QDateTime::currentDateTime());
    if (state == QLatin1String("running")) {
        // the terminal never started: the installer can't report anything, so don't leave the page locked
        if (g_launcher && g_launcher->finished && g_launcher->code != 0) {
            writeStatus(QStringLiteral("failed"));
            g_launcher.reset();
            return QStringLiteral("failed");
        }
        if (age > kStaleAfter) return QStringLiteral("idle");
    }
    return state == QLatin1String("running") || state == QLatin1String("ok") || state == QLatin1String("failed") ? state : QStringLiteral("idle");
}

// ---- status ----

void status(const std::function<void(const QJsonObject &)> &then) {
    const QString app = installedApp();
    const QString gh = which(QStringLiteral("gh"));
    const QString fld = folder();
    QJsonArray managers;
    for (const auto &m : kFileManagers)
        if (!which(QLatin1String(m.command)).isEmpty()) managers << QLatin1String(m.label);
    QJsonArray tail;
    const QStringList lines = readLines(dataFile(QStringLiteral("install.log")));
    for (int i = qMax(0, int(lines.size()) - kLogLines); i < lines.size(); ++i) tail << lines[i];
    QJsonObject out{
        {"folder", fld},
        {"folder_exists", QFileInfo(fullPath(fld)).isDir()},
        {"folder_icon", QFileInfo(inHome(QStringLiteral(".local/share/icons/hicolor/scalable/places/folder-vibe.svg"))).isFile()
                            || QFileInfo(inHome(QStringLiteral(".local/share/folio/plugins/vibe/places"))).isFile()},
        {"file_managers", managers},
        {"git", !which(QStringLiteral("git")).isEmpty()},
        {"gh", !gh.isEmpty()},
        {"source", QFileInfo(inHome(QStringLiteral("Documents/vibe"))).isDir()},
        {"setup", setupState()},
        {"log_tail", tail},
    };
    auto finish = std::make_shared<std::function<void(const QJsonValue &account, const QJsonValue &appInfo)>>();
    *finish = [out, then](const QJsonValue &account, const QJsonValue &appInfo) mutable {
        out["account"] = account;
        out["app"] = appInfo;
        then(out);
    };
    // the account's name, from gh's own settings: nothing is sent, and the token is not touched
    auto withAccount = [=](const QString &version) {
        auto appInfo = [=]() -> QJsonValue {
            if (app.isEmpty()) return QJsonValue(QJsonValue::Null);
            const QFileInfo fi(app);
            if (!fi.exists()) return QJsonValue(QJsonValue::Null);
            return QJsonObject{{"command", fi.fileName()}, {"version", version}, {"bytes", double(fi.size())}};
        };
        if (gh.isEmpty()) return (*finish)(QJsonValue(QJsonValue::Null), appInfo());
        answer(QStringLiteral("account"), inHome(QStringLiteral(".config/gh/hosts.yml")), gh, {QStringLiteral("config"), QStringLiteral("get"), QStringLiteral("-h"), QStringLiteral("github.com"), QStringLiteral("user")},
               [=](const QString &name) { (*finish)(name.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(name), appInfo()); });
    };
    if (app.isEmpty()) return withAccount({});
    answer(QStringLiteral("version"), app, app, {QStringLiteral("--version")}, [=](const QString &text) { withAccount(text.section(QLatin1Char(' '), -1)); });
}

// ---- the terminal ----

// The shell run in the terminal. Always leaves ok/failed in the status file: pipefail makes a failed `curl | bash` count, and a trap makes closing the terminal mid-run count too.
QString wrapper(const QString &path, bool folderIcon, bool source) {
    QStringList flags{QStringLiteral("--folder"), shellQuote(path)};
    if (!folderIcon) flags << QStringLiteral("--no-folder-icon");
    if (source) flags << QStringLiteral("--source");
    const QString fl = flags.join(QLatin1Char(' '));
    const QString st = shellQuote(dataFile(QStringLiteral("setup.status"))), local = shellQuote(inHome(QStringLiteral("Documents/vibe/install.sh")));
    return QStringLiteral("trap 'echo failed > %1' HUP TERM; set -o pipefail; "
                          "if [ -x %2 ]; then %2 %3; "
                          "else curl -fsSL %4 | bash -s -- %3; fi; rc=$?; "
                          "[ \"$(cat %1 2>/dev/null)\" = running ] && { [ $rc -eq 0 ] && echo ok > %1 || echo failed > %1; }; "
                          "echo; read -rp 'Press Enter to close. '")
        .arg(st, local, fl, kSetupUrl);
}

QString firstError(const QString &out, const QString &err, int code) {
    const QString text = (err.isEmpty() ? out : err).trimmed();
    return text.isEmpty() ? QStringLiteral("exit code %1").arg(code) : text.right(300);
}

bool boolField(const QJsonObject &body, const char *key, bool fallback, bool *valid) {
    const QJsonValue v = body.contains(QLatin1String(key)) ? body.value(QLatin1String(key)) : QJsonValue(fallback);
    if (!v.isBool()) *valid = false;
    return v.toBool();
}

}  // namespace

bool handle(const QString &method, const QStringList &seg, const QJsonValue &rawBody, const Done &done) {
    const QJsonObject body = rawBody.toObject();
    const int n = seg.size();   // "", "vibe", ...
    auto is = [&](const char *m) { return method == QLatin1String(m); };
    auto wrong = [&] { done(fail(QStringLiteral("method not allowed"), 405)); return true; };
    auto answerStatus = [done] { status([done](const QJsonObject &o) { done(ok(o)); }); };
    try {
        if (n == 2) {
            if (!is("GET")) return wrong();
            answerStatus();
            return true;
        }
        if (n != 3) { done(fail(QStringLiteral("not found"), 404)); return true; }
        const QString what = seg[2];
        if (what == QLatin1String("setup")) {
            if (!is("POST")) return wrong();
            // a folder, checked and quoted, and two booleans: nothing else reaches a command line
            bool valid = true;
            const bool icon = boolField(body, "folder_icon", true, &valid), source = boolField(body, "source", true, &valid);
            if (!valid) { done(fail(QStringLiteral("folder_icon and source must be true or false"))); return true; }
            const QString path = checkFolder(body.contains(QStringLiteral("folder")) ? body.value(QStringLiteral("folder")) : QJsonValue(kDefaultFolder));
            if (setupState() == QLatin1String("running")) throw VibeError{QStringLiteral("a setup is already running")};
            if (!hasSession()) throw VibeError{QStringLiteral("no logged-in desktop session to open a terminal in")};
            writeStatus(QStringLiteral("running"));
            auto launcher = std::make_shared<Launcher>();
            g_launcher = launcher;
            if (!launch(QStringLiteral("xdg-terminal-exec"), {QStringLiteral("bash"), QStringLiteral("-lc"), wrapper(path, icon, source)},
                        [launcher](int code, bool crashed) { launcher->finished = true; launcher->code = crashed ? 1 : code; })) {
                writeStatus(QStringLiteral("failed"));
                throw VibeError{QStringLiteral("could not open a terminal: xdg-terminal-exec could not be started")};
            }
            answerStatus();
            return true;
        }
        if (what == QLatin1String("open")) {
            if (!is("POST")) return wrong();
            const QString app = installedApp();
            if (app.isEmpty()) throw VibeError{QStringLiteral("Vibe is not installed: run Set up first")};
            if (!hasSession()) throw VibeError{QStringLiteral("no logged-in desktop session")};
            if (!launch(app, {})) throw VibeError{QStringLiteral("could not start Vibe: %1 could not be started").arg(app)};
            done(ok(QJsonObject{{"ok", true}}));
            return true;
        }
        if (what == QLatin1String("remove")) {
            if (!is("POST")) return wrong();
            // Vibe's own uninstaller, as the user. It removes only the files its installer listed: the Vibe folder and every project stay.
            const QString script = dataFile(QStringLiteral("uninstall.sh"));
            if (setupState() == QLatin1String("running")) throw VibeError{QStringLiteral("a setup is running: wait until it is done")};
            if (installedApp().isEmpty() || !QFileInfo(script).isFile()) throw VibeError{QStringLiteral("Vibe is not installed")};
            auto *p = new QProcess(QCoreApplication::instance());
            p->setProcessEnvironment(toolEnvironment());
            p->setStandardInputFile(QProcess::nullDevice());
            p->setWorkingDirectory(QStringLiteral("/"));
            auto settled = std::make_shared<bool>(false);
            auto settle = [=](bool timedOut, int code, const QString &why) {
                if (*settled) return;
                *settled = true;
                const QString out = QString::fromUtf8(p->readAllStandardOutput()), err = QString::fromUtf8(p->readAllStandardError());
                p->deleteLater();
                if (timedOut) return done(fail(QStringLiteral("the uninstaller did not finish: %1").arg(why)));
                if (code != 0) return done(fail(QStringLiteral("the uninstaller failed: ") + firstError(out, err, code)));
                answerStatus();
            };
            QObject::connect(p, &QProcess::finished, p, [=](int code, QProcess::ExitStatus st) { settle(false, st == QProcess::CrashExit ? 1 : code, {}); });
            QObject::connect(p, &QProcess::errorOccurred, p, [=](QProcess::ProcessError e) { if (e == QProcess::FailedToStart) settle(true, 0, p->errorString()); });
            auto *timer = new QTimer(p);
            timer->setSingleShot(true);
            QObject::connect(timer, &QTimer::timeout, p, [=] { p->kill(); settle(true, 0, QStringLiteral("timed out")); });
            timer->start(60000);
            const QString bash = systemTool(QStringLiteral("bash"));
            if (bash.isEmpty()) { p->deleteLater(); throw VibeError{QStringLiteral("the uninstaller did not finish: bash was not found")}; }
            p->start(bash, {script});
            return true;
        }
        done(fail(QStringLiteral("not found"), 404));
        return true;
    } catch (const VibeError &e) {
        done(fail(e.message));
        return true;
    }
}

}  // namespace usertools::vibe
