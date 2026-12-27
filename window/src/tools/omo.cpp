// Set up and open Omo Agent (a local LLM engine): a port of backend/coolpilot/omo_agent.py and routes/omo_agent.py. Runs in the window, as the user.
//
// The installer is https://github.com/ahmad-el-abdallah/omo-agent (install.sh). It needs sudo for pacman/CUDA, so it is opened in a terminal, where the
// password prompt works. It reports through a status file (`running|ok|failed`) and a log in ~/.local/share/omo-agent/, which this only reads.
// The URLs keep the product's old name, omega-agent.
#include "usertools.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSaveFile>
#include <QStandardPaths>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <memory>

namespace usertools::omo {
namespace {

constexpr qint64 kStaleAfter = 6 * 3600;   // a "running" status this old is a leftover, not a live install
constexpr int kLogLines = 40;
const QStringList kVariants{QStringLiteral("none"), QStringLiteral("fast"), QStringLiteral("quality"), QStringLiteral("both")};
const QString kSetupUrl = QStringLiteral("https://raw.githubusercontent.com/ahmad-el-abdallah/omo-agent/main/install.sh");

struct OmoError { QString message; };

// COOLPILOT_OMEGA_HOME replaces the user's home for every path here (tests)
QString homeDir() {
    const QString given = qEnvironmentVariable("COOLPILOT_OMEGA_HOME");
    return given.isEmpty() ? QDir::homePath() : given;
}
QString inHome(const QString &rel) { return homeDir() + QLatin1Char('/') + rel; }
QString dataDir() { return inHome(QStringLiteral(".local/share/omo-agent")); }
QString statusFile() { return dataDir() + QStringLiteral("/setup.status"); }
QString appConfig() { return inHome(QStringLiteral(".config/omo-agent/config.json")); }
QString appBin() { return inHome(QStringLiteral(".local/bin/omo-agent")); }
QString modelsRoot() { return inHome(QStringLiteral("omo-models")); }   // where the installer imports models and the app's picker looks
QString defaultModel() { return modelsRoot() + QStringLiteral("/qwen4-uncensored-iq2xs.omega"); }   // what install.sh picks first (fast)
QString nvcc() {
    const QString given = qEnvironmentVariable("COOLPILOT_NVCC");
    return given.isEmpty() ? QStringLiteral("/opt/cuda/bin/nvcc") : given;
}
QStringList installers() {
    return {inHome(QStringLiteral("omo-agent/install.sh")), inHome(QStringLiteral("Vibe/omo-agent/install.sh")), inHome(QStringLiteral("Documents/omo-agent/install.sh"))};
}

QJsonObject config() {
    QFile f(appConfig());
    if (!f.open(QIODevice::ReadOnly)) return {};
    return QJsonDocument::fromJson(f.readAll()).object();   // anything but an object counts as no config
}

// Python's truthiness for a value of the config
bool truthy(const QJsonValue &v) {
    switch (v.type()) {
    case QJsonValue::Bool: return v.toBool();
    case QJsonValue::Double: return v.toDouble() != 0;
    case QJsonValue::String: return !v.toString().isEmpty();
    case QJsonValue::Array: return !v.toArray().isEmpty();
    case QJsonValue::Object: return !v.toObject().isEmpty();
    default: return false;
    }
}

// os.path.realpath(os.path.expanduser(path))
QString real(const QString &path) {
    QString p = path;
    if (p == QLatin1String("~") || p.startsWith(QLatin1String("~/"))) p = QDir::homePath() + p.mid(1);
    return realPath(p);
}

// ---- the setup state ----

struct Launcher {
    bool finished = false;
    int code = 0;
};
std::shared_ptr<Launcher> g_launcher;

void writeStatus(const QString &state) { writeText(statusFile(), state + QLatin1Char('\n')); }

QString setupState() {
    QFile f(statusFile());
    if (!f.open(QIODevice::ReadOnly)) return QStringLiteral("idle");
    const QString state = QString::fromUtf8(f.readAll()).trimmed();
    const qint64 age = QFileInfo(statusFile()).lastModified().secsTo(QDateTime::currentDateTime());
    if (state == QLatin1String("running")) {
        // the terminal never started (no terminal found, wrong display...): the installer cannot report anything, so do not leave the page locked for hours
        if (g_launcher && g_launcher->finished && g_launcher->code != 0) {
            writeStatus(QStringLiteral("failed"));
            g_launcher.reset();
            return QStringLiteral("failed");
        }
        if (age > kStaleAfter) return QStringLiteral("idle");
    }
    return state == QLatin1String("running") || state == QLatin1String("ok") || state == QLatin1String("failed") ? state : QStringLiteral("idle");
}

QJsonArray logTail() {
    QFile f(inHome(QStringLiteral(".local/share/omo-agent/install.log")));
    if (!f.open(QIODevice::ReadOnly)) return {};
    QString text = QString::fromUtf8(f.readAll());   // text mode: \r\n and \r end a line, like \n
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n")).replace(QLatin1Char('\r'), QLatin1Char('\n'));
    QStringList lines = text.split(QLatin1Char('\n'));
    if (!lines.isEmpty() && lines.last().isEmpty()) lines.removeLast();
    QJsonArray out;
    for (int i = qMax(0, int(lines.size()) - kLogLines); i < lines.size(); ++i) out << lines[i];
    return out;
}

// ---- the models ----

QJsonValue folderBytes(const QString &path) {
    // an imported GGUF's size from its gguf.json, else the folder's own files (links not followed)
    QFile g(path + QStringLiteral("/gguf.json"));
    if (g.open(QIODevice::ReadOnly)) {
        const QJsonValue size = QJsonDocument::fromJson(g.readAll()).object().value(QStringLiteral("size"));
        if (size.isDouble() && size.toDouble() == std::floor(size.toDouble())) return size;
    }
    const QFileInfo info(path);
    if (!info.exists()) return QJsonValue(QJsonValue::Null);
    static QHash<QString, double> sizes;   // (folder, its mtime) -> bytes, so the 2 s poll does not walk 19 GB folders
    const QString key = path + QLatin1Char('|') + QString::number(info.lastModified().toMSecsSinceEpoch());
    auto found = sizes.constFind(key);
    if (found == sizes.constEnd()) {
        double total = 0;
        QDirIterator it(path, QDir::Files | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            it.next();
            const QFileInfo f = it.fileInfo();
            if (!f.isSymLink()) total += double(f.size());
        }
        found = sizes.insert(key, total);
    }
    return found.value();
}

// The name the app's picker shows: the import's omega_gguf.name, else the folder name
QString modelName(const QString &path) {
    QFile f(path + QStringLiteral("/config.json"));
    if (f.open(QIODevice::ReadOnly)) {
        const QJsonValue gg = QJsonDocument::fromJson(f.readAll()).object().value(QStringLiteral("omega_gguf"));
        if (gg.isObject() && gg.toObject().value(QStringLiteral("name")).isString() && !gg.toObject().value(QStringLiteral("name")).toString().trimmed().isEmpty())
            return gg.toObject().value(QStringLiteral("name")).toString().trimmed();
    }
    return QFileInfo(path).fileName();
}

// The models the installer and the app's picker know: the folders of the models folder Omo Agent can load
QJsonArray models(const QJsonObject &cfg, const QString &running) {
    const QString def = real(truthy(cfg["model"]) && cfg["model"].isString() ? cfg["model"].toString() : defaultModel());
    QJsonArray rows;
    QStringList names = QDir(modelsRoot()).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System);
    std::sort(names.begin(), names.end());
    for (const QString &entry : names) {
        const QString d = modelsRoot() + QLatin1Char('/') + entry;
        if (entry.startsWith(QLatin1Char('.')) || !QFileInfo(d).isDir()) continue;
        if (!QFileInfo(d + QStringLiteral("/config.json")).isFile() && !QFileInfo(d + QStringLiteral("/gguf.json")).isFile()) continue;
        const QString r = real(d);
        rows << QJsonObject{{"path", r}, {"name", modelName(d)}, {"bytes", folderBytes(d)}, {"default", r == def}, {"running", !running.isEmpty() && r == running}};
    }
    return rows;
}

// The model folder the `omega serve` on this port was started with (its pidfile, checked against /proc)
QString runningModel(int port) {
    QFile f(QStringLiteral("/tmp/omega-serve-%1.pid").arg(port));
    if (!f.open(QIODevice::ReadOnly)) return {};
    const QString text = QString::fromUtf8(f.readAll()).trimmed();
    const QString pidText = text.section(QLatin1Char(' '), 0, 0);
    QString model = text.contains(QLatin1Char(' ')) ? text.section(QLatin1Char(' '), 1) : QString();
    bool ok = false;
    const qint64 pid = pidText.toLongLong(&ok);
    if (!ok) return {};
    QFile cmd(QStringLiteral("/proc/%1/cmdline").arg(pid));
    if (!cmd.open(QIODevice::ReadOnly)) return {};
    const QList<QByteArray> argv = cmd.readAll().split('\0');
    // `omega serve`, or `omega web` (the Omo Agent window's way), which runs the same server in its own process
    if ((!argv.contains("serve") && !argv.contains("web")) || model.isEmpty()) return {};
    if (!(model.startsWith(QLatin1Char('/')) || model.startsWith(QLatin1Char('~')))) {
        const QString cwd = QFile::symLinkTarget(QStringLiteral("/proc/%1/cwd").arg(pid));
        if (cwd.isEmpty()) return {};
        model = cwd + QLatin1Char('/') + model;
    }
    return real(model);
}

// Does something answer 200 to /health on this port? Asked for half a second at most.
void serviceUp(int port, const std::function<void(bool)> &then) {
    static QNetworkAccessManager *manager = new QNetworkAccessManager(QCoreApplication::instance());
    QNetworkRequest request{QUrl(QStringLiteral("http://127.0.0.1:%1/health").arg(port))};
    request.setTransferTimeout(500);
    QNetworkReply *reply = manager->get(request);
    QObject::connect(reply, &QNetworkReply::finished, reply, [reply, then] {
        const bool up = reply->error() == QNetworkReply::NoError && reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 200;
        reply->deleteLater();
        then(up);
    });
}

bool engineFound(const QJsonObject &cfg, const QString &installer) {
    QStringList candidates;
    if (truthy(cfg["omega"]) && cfg["omega"].isString()) candidates << QFileInfo(cfg["omega"].toString()).dir().path() + QStringLiteral("/qwen38");
    if (!installer.isEmpty()) candidates << QFileInfo(installer).dir().path() + QStringLiteral("/c/qwen38");
    for (const QString &p : candidates)
        if (QFileInfo(p).isFile()) return true;
    return false;
}

void status(const std::function<void(const QJsonObject &)> &then) {
    const QJsonObject cfg = config();
    QString installer;
    for (const QString &p : installers())
        if (QFileInfo(p).isFile()) { installer = p; break; }
    const int port = cfg["api_port"].isDouble() && cfg["api_port"].toDouble() == std::floor(cfg["api_port"].toDouble()) ? cfg["api_port"].toInt() : 8100;
    serviceUp(port, [=](bool up) {
        const QString running = up ? runningModel(port) : QString();
        const QJsonValue def = truthy(cfg["model"]) && cfg["model"].isString() ? cfg["model"] : QJsonValue(defaultModel());
        then(QJsonObject{
            {"nvidia", QFileInfo::exists(QStringLiteral("/proc/driver/nvidia/version")) || !QStandardPaths::findExecutable(QStringLiteral("nvidia-smi")).isEmpty()},
            {"cuda", QFileInfo(nvcc()).isFile()},
            {"installer", installer.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(installer)},
            {"engine", engineFound(cfg, installer)},
            {"app", QFileInfo(appBin()).isFile()},
            {"model", QFileInfo(def.toString()).isDir()},
            {"models", models(cfg, running)},
            {"default_model", real(def.toString())},
            {"running_model", running.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(running)},
            {"service", up},
            {"setup", setupState()},
            {"log_tail", logTail()},
        });
    });
}

// Point the Omo Agent window at another installed model (its config's `model`); applies on its next start
void setDefaultModel(const QJsonValue &path) {
    if (!path.isString() || path.toString().isEmpty()) throw OmoError{QStringLiteral("no model given")};
    QJsonObject cfg = config();
    const QString r = real(path.toString());
    bool known = false;
    for (const QJsonValue &m : models(cfg, {}))
        if (m.toObject()["path"].toString() == r) known = true;
    if (!known) throw OmoError{QStringLiteral("not one of the installed models")};
    if (!QFileInfo(appConfig()).isFile()) throw OmoError{QStringLiteral("the Omo Agent app has no config yet: run Set up first")};
    cfg["model"] = r;
    QSaveFile f(appConfig());   // the app runs as the user and rewrites its own config
    if (!f.open(QIODevice::WriteOnly)) throw OmoError{QStringLiteral("could not write the Omo Agent app's config: %1").arg(f.errorString())};
    f.write(QJsonDocument(cfg).toJson(QJsonDocument::Indented));
    if (!f.commit()) throw OmoError{QStringLiteral("could not write the Omo Agent app's config: %1").arg(f.errorString())};
}

// The shell run in the terminal. Always leaves ok/failed in the status file: pipefail makes a failed `curl | bash` count, and a trap makes closing the terminal mid-run count too.
QString wrapper(const QString &variant, bool cpu) {
    if (!kVariants.contains(variant)) throw OmoError{QStringLiteral("unknown model choice: %1").arg(variant)};
    QStringList flags = variant == QLatin1String("none") ? QStringList{QStringLiteral("--no-model")} : QStringList{QStringLiteral("--yes"), QStringLiteral("--model"), variant};
    if (cpu) flags << QStringLiteral("--cpu");
    const QString fl = flags.join(QLatin1Char(' ')), st = shellQuote(statusFile());
    return QStringLiteral("trap 'echo failed > %1' HUP TERM; set -o pipefail; "
                          "( for d in \"$HOME/omo-agent\" \"$HOME/Vibe/omo-agent\" \"$HOME/Documents/omo-agent\"; do "
                          "if [ -x \"$d/install.sh\" ]; then exec \"$d/install.sh\" %2; fi; done; "
                          "curl -fsSL %3 | bash -s -- %2 ); rc=$?; "
                          "[ \"$(cat %1 2>/dev/null)\" = running ] && { [ $rc -eq 0 ] && echo ok > %1 || echo failed > %1; }; "
                          "echo; read -rp 'Press Enter to close. '")
        .arg(st, fl, kSetupUrl);
}

}  // namespace

bool handle(const QString &method, const QStringList &seg, const QJsonValue &rawBody, const Done &done) {
    const QJsonObject body = rawBody.toObject();
    const int n = seg.size();   // "", "omega-agent", ...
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
            // a whitelisted word and booleans only: nothing else from the request reaches the command line.
            // `variant` is the model choice (none/fast/quality/both); the older boolean `model` still works.
            for (const char *k : {"model", "cpu"})
                if (body.contains(QLatin1String(k)) && !body.value(QLatin1String(k)).isBool()) {
                    done(fail(QStringLiteral("model and cpu must be true or false")));
                    return true;
                }
            QJsonValue variantValue = body.value(QStringLiteral("variant"));
            if (variantValue.isNull() || variantValue.isUndefined())
                variantValue = (body.contains(QStringLiteral("model")) ? body.value(QStringLiteral("model")).toBool() : true) ? QStringLiteral("fast") : QStringLiteral("none");
            if (!variantValue.isString() || !kVariants.contains(variantValue.toString())) {
                done(fail(QStringLiteral("variant must be one of: ") + kVariants.join(QStringLiteral(", "))));
                return true;
            }
            const QString variant = variantValue.toString();
            const bool cpu = body.value(QStringLiteral("cpu")).toBool();
            const QString shell = wrapper(variant, cpu);
            if (setupState() == QLatin1String("running")) throw OmoError{QStringLiteral("a setup is already running")};
            if (!hasSession()) throw OmoError{QStringLiteral("no logged-in desktop session to open a terminal in")};
            writeStatus(QStringLiteral("running"));
            auto launcher = std::make_shared<Launcher>();
            g_launcher = launcher;
            if (!launch(QStringLiteral("xdg-terminal-exec"), {QStringLiteral("bash"), QStringLiteral("-lc"), shell},
                        [launcher](int code, bool crashed) { launcher->finished = true; launcher->code = crashed ? 1 : code; })) {
                writeStatus(QStringLiteral("failed"));
                throw OmoError{QStringLiteral("could not open a terminal: xdg-terminal-exec could not be started")};
            }
            answerStatus();
            return true;
        }
        if (what == QLatin1String("default")) {
            if (!is("POST")) return wrong();
            setDefaultModel(body.value(QStringLiteral("path")));
            answerStatus();
            return true;
        }
        if (what == QLatin1String("open")) {
            if (!is("POST")) return wrong();
            if (!QFileInfo(appBin()).isFile()) throw OmoError{QStringLiteral("the Omo Agent app is not installed: run Set up first")};
            if (!hasSession()) throw OmoError{QStringLiteral("no logged-in desktop session")};
            if (!launch(appBin(), {})) throw OmoError{QStringLiteral("could not start Omo Agent: %1 could not be started").arg(appBin())};
            done(ok(QJsonObject{{"ok", true}}));
            return true;
        }
        done(fail(QStringLiteral("not found"), 404));
        return true;
    } catch (const OmoError &e) {
        done(fail(e.message));
        return true;
    }
}

}  // namespace usertools::omo
