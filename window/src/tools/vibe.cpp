// Set up, open and remove Vibe (a desktop app for code projects).
//
// The installer is https://github.com/ahmad-el-abdallah/vibe (install.sh). It installs for one user and asks for a
// password only for system packages, so it is opened in a terminal. It reports through a status file
// (`running|ok|failed`) and a log in ~/.local/share/vibe/, which this only reads. GitHub sign-in belongs to `gh`: the
// page only learns the account's name, never a token or a repository. Runs in the window, as the user: no root, no
// runuser, no session lookup (the session is ours).
#include "terminalsetup.h"
#include "usertools.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QRegularExpression>
#include <QTimer>

#include <memory>

namespace usertools::vibe {
namespace {

const QString SETUP_URL = QStringLiteral("https://raw.githubusercontent.com/ahmad-el-abdallah/vibe/main/install.sh");
const QString DEFAULT_FOLDER = QStringLiteral("~/Vibe");
constexpr int LOG_LINES = 40;

struct FileManager {
    const char *command, *label;
};
constexpr FileManager FILE_MANAGERS[] = {
    {"folio", "Folio"}, {"nautilus", "GNOME Files"}, {"dolphin", "Dolphin"},       {"nemo", "Nemo"},
    {"caja", "Caja"},   {"thunar", "Thunar"},        {"pcmanfm-qt", "PCManFM-Qt"}, {"pcmanfm", "PCManFM"}};

QString inHome(const QString &rel) { return home() + QLatin1Char('/') + rel; }
QString dataFile(const QString &name) { return inHome(QStringLiteral(".local/share/vibe/") + name); }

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
    return DEFAULT_FOLDER;
}

bool printable(const QString &s) { // Python's str.isprintable: no control, format, surrogate, private, unassigned, line
                                   // or paragraph separator, or space other than " "
    for (const QChar c : s) {
        if (c == QLatin1Char(' ')) continue;
        switch (c.category()) {
        case QChar::Other_Control:
        case QChar::Other_Format:
        case QChar::Other_Surrogate:
        case QChar::Other_PrivateUse:
        case QChar::Other_NotAssigned:
        case QChar::Separator_Line:
        case QChar::Separator_Paragraph:
        case QChar::Separator_Space: return false;
        default: break;
        }
    }
    return true;
}

QString normPath(const QString &path) { // os.path.normpath for an absolute path with no ".." in it
    QStringList parts;
    for (const QString &p : path.split(QLatin1Char('/')))
        if (!p.isEmpty() && p != QLatin1String(".")) parts << p;
    return QLatin1Char('/') + parts.join(QLatin1Char('/'));
}

// The full path of a folder the page asked for. Only a folder inside the user's home is accepted.
QString checkFolder(const QJsonValue &given) {
    if (!given.isString() || given.toString().trimmed().isEmpty())
        throw Refusal{QStringLiteral("give a folder, such as ~/Vibe")};
    const QString f = given.toString().trimmed();
    if (f.size() > 1000 || !printable(f))
        throw Refusal{QStringLiteral("that folder name has characters that can't be used")};
    QString path = fullPath(f);
    if (!path.startsWith(QLatin1Char('/')) || path.split(QLatin1Char('/')).contains(QStringLiteral("..")))
        throw Refusal{QStringLiteral("write the whole path, such as ~/Vibe")};
    path = normPath(path);
    // also where links lead: ~/link may point outside the home folder
    const QString h = home();
    if (!path.startsWith(h + QLatin1Char('/')) || !realPath(path).startsWith(realPath(h) + QLatin1Char('/')))
        throw Refusal{QStringLiteral("the folder must be inside your home folder")};
    const QFileInfo info(path);
    if ((info.exists() || info.isSymLink()) && !info.isDir())
        throw Refusal{QStringLiteral("%1 is a file, not a folder").arg(tilde(path))};
    return path;
}

// ---- the setup state

QString statusFile() { return dataFile(QStringLiteral("setup.status")); }
TerminalSetup g_setup(statusFile, 2 * 3600);

// ---- status

void status(const std::function<void(const QJsonObject &)> &then) {
    const QString app = installedApp();
    const QString gh = which(QStringLiteral("gh"));
    const QString fld = folder();
    QJsonArray managers;
    for (const auto &m : FILE_MANAGERS)
        if (!which(QLatin1String(m.command)).isEmpty()) managers << QLatin1String(m.label);
    QJsonObject out{
        {"folder", fld},
        {"folder_exists", QFileInfo(fullPath(fld)).isDir()},
        {"folder_icon",
         QFileInfo(inHome(QStringLiteral(".local/share/icons/hicolor/scalable/places/folder-vibe.svg"))).isFile() ||
             QFileInfo(inHome(QStringLiteral(".local/share/folio/plugins/vibe/places"))).isFile()},
        {"file_managers", managers},
        {"git", !which(QStringLiteral("git")).isEmpty()},
        {"gh", !gh.isEmpty()},
        {"source", QFileInfo(inHome(QStringLiteral("Documents/vibe"))).isDir()},
        {"setup", g_setup.state()},
        {"log_tail", lastLines(readLines(dataFile(QStringLiteral("install.log"))), LOG_LINES)},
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
        answer(QStringLiteral("account"), inHome(QStringLiteral(".config/gh/hosts.yml")), gh,
               {QStringLiteral("config"), QStringLiteral("get"), QStringLiteral("-h"), QStringLiteral("github.com"),
                QStringLiteral("user")},
               [=](const QString &name) {
                   (*finish)(name.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(name), appInfo());
               });
    };
    if (app.isEmpty()) return withAccount({});
    answer(QStringLiteral("version"), app, app, {QStringLiteral("--version")},
           [=](const QString &text) { withAccount(text.section(QLatin1Char(' '), -1)); });
}

// ---- the terminal

QString installCommand(const QString &path, bool folderIcon, bool source) {
    QStringList flags{QStringLiteral("--folder"), shellQuote(path)};
    if (!folderIcon) flags << QStringLiteral("--no-folder-icon");
    if (source) flags << QStringLiteral("--source");
    return QStringLiteral("if [ -x %1 ]; then %1 %2; else curl -fsSL %3 | bash -s -- %2; fi")
        .arg(shellQuote(inHome(QStringLiteral("Documents/vibe/install.sh"))), flags.join(QLatin1Char(' ')), SETUP_URL);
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

} // namespace

bool handle(const QString &method, const QStringList &seg, const QJsonValue &rawBody, const Done &done) {
    const QJsonObject body = rawBody.toObject();
    const int n = seg.size(); // "", "vibe", ...
    auto is = [&](const char *m) { return method == QLatin1String(m); };
    auto wrong = [&] {
        done(fail(QStringLiteral("method not allowed"), 405));
        return true;
    };
    auto answerStatus = [done] { status([done](const QJsonObject &o) { done(ok(o)); }); };
    try {
        if (n == 2) {
            if (!is("GET")) return wrong();
            answerStatus();
            return true;
        }
        if (n != 3) {
            done(fail(QStringLiteral("not found"), 404));
            return true;
        }
        const QString what = seg[2];
        if (what == QLatin1String("setup")) {
            if (!is("POST")) return wrong();
            // a folder, checked and quoted, and two booleans: nothing else reaches a command line
            bool valid = true;
            const bool icon = boolField(body, "folder_icon", true, &valid),
                       source = boolField(body, "source", true, &valid);
            if (!valid) {
                done(fail(QStringLiteral("folder_icon and source must be true or false")));
                return true;
            }
            const QString path =
                checkFolder(body.contains(QStringLiteral("folder")) ? body.value(QStringLiteral("folder"))
                                                                    : QJsonValue(DEFAULT_FOLDER));
            g_setup.start(installCommand(path, icon, source));
            answerStatus();
            return true;
        }
        if (what == QLatin1String("open")) {
            if (!is("POST")) return wrong();
            const QString app = installedApp();
            if (app.isEmpty()) throw Refusal{QStringLiteral("Vibe is not installed: run Set up first")};
            openApp(QStringLiteral("Vibe"), app);
            done(ok(QJsonObject{{"ok", true}}));
            return true;
        }
        if (what == QLatin1String("remove")) {
            if (!is("POST")) return wrong();
            // Vibe's own uninstaller, as the user. It removes only the files its installer listed: the Vibe folder and
            // every project stay.
            const QString script = dataFile(QStringLiteral("uninstall.sh"));
            if (g_setup.state() == QLatin1String("running"))
                throw Refusal{QStringLiteral("a setup is running: wait until it is done")};
            if (installedApp().isEmpty() || !QFileInfo(script).isFile())
                throw Refusal{QStringLiteral("Vibe is not installed")};
            auto *p = new QProcess(QCoreApplication::instance());
            p->setProcessEnvironment(toolEnvironment());
            p->setStandardInputFile(QProcess::nullDevice());
            p->setWorkingDirectory(QStringLiteral("/"));
            auto settled = std::make_shared<bool>(false);
            auto settle = [=](bool timedOut, int code, const QString &why) {
                if (*settled) return;
                *settled = true;
                const QString out = QString::fromUtf8(p->readAllStandardOutput()),
                              err = QString::fromUtf8(p->readAllStandardError());
                p->deleteLater();
                if (timedOut) return done(fail(QStringLiteral("the uninstaller did not finish: %1").arg(why)));
                if (code != 0)
                    return done(fail(QStringLiteral("the uninstaller failed: ") + firstError(out, err, code)));
                answerStatus();
            };
            QObject::connect(p, &QProcess::finished, p, [=](int code, QProcess::ExitStatus st) {
                settle(false, st == QProcess::CrashExit ? 1 : code, {});
            });
            QObject::connect(p, &QProcess::errorOccurred, p, [=](QProcess::ProcessError e) {
                if (e == QProcess::FailedToStart) settle(true, 0, p->errorString());
            });
            auto *timer = new QTimer(p);
            timer->setSingleShot(true);
            QObject::connect(timer, &QTimer::timeout, p, [=] {
                p->kill();
                settle(true, 0, QStringLiteral("timed out"));
            });
            timer->start(60000);
            const QString bash = systemTool(QStringLiteral("bash"));
            if (bash.isEmpty()) {
                p->deleteLater();
                throw Refusal{QStringLiteral("the uninstaller did not finish: bash was not found")};
            }
            p->start(bash, {script});
            return true;
        }
        done(fail(QStringLiteral("not found"), 404));
        return true;
    } catch (const Refusal &e) {
        done(fail(e.message));
        return true;
    }
}

} // namespace usertools::vibe
