#include "desktop/session.h"

#include "base/tools.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QProcess>
#include <QProcessEnvironment>
#include <QStandardPaths>
#include <QTimer>

#include <algorithm>
#include <cerrno>
#include <fcntl.h>
#include <functional>
#include <grp.h>
#include <memory>
#include <pwd.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace session {

namespace {

QString g_runUser = QStringLiteral("/run/user");

bool hyprRunning(const QString &folder) {
    QFile f(folder + QStringLiteral("/hyprland.lock"));
    if (!f.open(QIODevice::ReadOnly)) return false;
    bool ok = false;
    const qint64 pid = f.readLine().trimmed().toLongLong(&ok);
    return ok && QFileInfo(QStringLiteral("/proc/%1").arg(pid)).isDir();
}

// The environment a program of uid's session gets: built, not inherited (the service's own, a unit's or root's, isn't
// the user's)
QProcessEnvironment sessionEnvironment(const QString &homeDir, const QString &rundir, const QStringList &extraEnv) {
    QProcessEnvironment env;
    env.insert(QStringLiteral("PATH"), qEnvironmentVariable("PATH", QStringLiteral("/usr/local/bin:/usr/bin:/bin")));
    env.insert(QStringLiteral("HOME"), homeDir);
    env.insert(QStringLiteral("XDG_RUNTIME_DIR"), rundir);
    env.insert(QStringLiteral("DBUS_SESSION_BUS_ADDRESS"), QStringLiteral("unix:path=%1/bus").arg(rundir));
    for (const QString &kv : extraEnv) env.insert(kv.section(QLatin1Char('='), 0, 0), kv.section(QLatin1Char('='), 1));
    return env;
}

bool mustDropRights(uint uid) { return ::geteuid() == 0 && uid != 0; }

// In the child, before exec: leave root's groups first, then the group, then the user (after setuid there is no right
// to change either)
bool becomeUser(uint uid, gid_t gid) {
    return ::setgroups(0, nullptr) == 0 && ::setgid(gid) == 0 && ::setuid(uid) == 0;
}

std::function<void()> dropToUser(uint uid, gid_t gid) {
    if (!mustDropRights(uid)) return {};
    return [uid, gid]() {
        if (!becomeUser(uid, gid)) ::_exit(126);
    };
}

} // namespace

void setRunUser(const QString &dir) { g_runUser = dir; }

QList<QPair<uint, QString>> sessions() {
    QList<QPair<uint, QString>> out;
    const uint me = ::geteuid();
    QStringList names = QDir(g_runUser).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    std::sort(names.begin(), names.end());
    for (const QString &name : names) {
        bool isNumber = false;
        const uint uid = name.toUInt(&isNumber);
        if (!isNumber) continue;
        // root: every real user (not gdm/sddm greeters); a normal user: only themselves
        if ((me == 0 ? uid >= 1000 : uid == me) &&
            QFileInfo::exists(g_runUser + QLatin1Char('/') + name + QStringLiteral("/bus")))
            out.append({uid, g_runUser + QLatin1Char('/') + name});
    }
    return out;
}

std::optional<QString> hyprSignature(const QString &rundir) {
    QFileInfoList sigs = QDir(rundir + QStringLiteral("/hypr")).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
    if (sigs.isEmpty()) return std::nullopt;
    std::sort(sigs.begin(), sigs.end(),
              [](const QFileInfo &a, const QFileInfo &b) { return a.lastModified() > b.lastModified(); });
    for (const QFileInfo &i : sigs)
        if (hyprRunning(i.absoluteFilePath())) return i.fileName();
    return sigs.first().fileName();
}

QString waylandSocket(const QString &rundir) {
    QStringList names =
        QDir(rundir).entryList({QStringLiteral("wayland-*")}, QDir::AllEntries | QDir::System | QDir::NoDotAndDotDot);
    std::sort(names.begin(), names.end());
    for (const QString &n : names)
        if (!n.endsWith(QStringLiteral(".lock"))) return n;
    return {};
}

QString processName(const QString &procDir) {
    QFile comm(procDir + QStringLiteral("/comm"));
    return comm.open(QIODevice::ReadOnly) ? QString::fromUtf8(comm.readAll()).trimmed() : QString();
}

std::optional<QHash<QString, QString>> processEnvironment(const QString &procDir) {
    QFile environ(procDir + QStringLiteral("/environ"));
    if (!environ.open(QIODevice::ReadOnly)) return std::nullopt;
    QHash<QString, QString> env;
    for (const QByteArray &part : environ.readAll().split('\0')) {
        const int eq = part.indexOf('=');
        if (eq >= 0) env.insert(QString::fromUtf8(part.left(eq)), QString::fromUtf8(part.mid(eq + 1)));
    }
    return env;
}

std::optional<QPair<uint, QString>> findHyprland() {
    for (const auto &s : sessions())
        if (hyprSignature(s.second)) return s;
    return std::nullopt;
}

QString home(uint uid) {
    const QByteArray over = qgetenv("COOLPILOT_SESSION_HOME");
    if (!over.isEmpty()) return QString::fromLocal8Bit(over);
    const passwd *pw = ::getpwuid(uid);
    return pw ? QString::fromLocal8Bit(pw->pw_dir) : QString();
}

bool startAsUser(uint uid, const QString &rundir, const QStringList &cmd, const QStringList &extraEnv) {
    if (cmd.isEmpty()) return false;
    const passwd *pw = ::getpwuid(uid);
    const QString homeDir = home(uid);
    if (!pw || homeDir.isEmpty()) return false;
    const QString program = QStandardPaths::findExecutable(cmd.first());
    if (program.isEmpty()) return false;
    const gid_t gid = pw->pw_gid;
    const bool drop = mustDropRights(uid);

    // Everything the child needs is made before the fork: after it only plain system calls are safe.
    // Plain POSIX and not a QProcess: a QProcess that is still running is killed when it is destroyed (when the service
    // or `--apply` ends), and Qt's startDetached doesn't run the privilege drop before Qt 6.12 (tried on 6.4.2).
    QList<QByteArray> argvStore, envStore;
    argvStore.append(QFile::encodeName(program));
    for (const QString &a : cmd.mid(1)) argvStore.append(a.toLocal8Bit());
    for (const QString &kv : sessionEnvironment(homeDir, rundir, extraEnv).toStringList())
        envStore.append(kv.toLocal8Bit());
    std::vector<char *> argv, envp;
    for (QByteArray &a : argvStore) argv.push_back(a.data());
    argv.push_back(nullptr);
    for (QByteArray &e : envStore) envp.push_back(e.data());
    envp.push_back(nullptr);

    int report[2]; // the child writes its errno here if the program can't be started; the pipe closes by itself when it
                   // can
    if (::pipe2(report, O_CLOEXEC) != 0) return false;
    const pid_t first = ::fork();
    if (first < 0) {
        ::close(report[0]);
        ::close(report[1]);
        return false;
    }
    if (first == 0) {
        // a session of its own, then a second fork so nothing is left for the service to wait for or to kill
        ::setsid();
        const pid_t second = ::fork();
        if (second != 0) ::_exit(second < 0 ? 127 : 0);
        const int nul = ::open("/dev/null", O_RDWR);
        if (nul >= 0) {
            ::dup2(nul, 0);
            ::dup2(nul, 1);
            ::dup2(nul, 2);
        }
        int err = 0;
        if (drop && !becomeUser(uid, gid))
            err = EPERM;
        else {
            ::execve(argv[0], argv.data(), envp.data());
            err = errno;
        }
        const ssize_t ignored = ::write(report[1], &err, sizeof err);
        (void)ignored;
        ::_exit(127);
    }
    ::close(report[1]);
    int status = 0;
    while (::waitpid(first, &status, 0) < 0 && errno == EINTR) {
    }
    int err = 0;
    const ssize_t got =
        ::read(report[0], &err, sizeof err); // returns when the program has been started (the pipe closes on exec)
    ::close(report[0]);
    return WIFEXITED(status) && WEXITSTATUS(status) == 0 && got <= 0;
}

std::optional<tools::Output> runAsUser(uint uid, const QString &rundir, const QStringList &cmd,
                                       const QStringList &extraEnv, int timeoutMs) {
    if (cmd.isEmpty()) return std::nullopt;
    const passwd *pw = ::getpwuid(uid);
    const QString homeDir = home(uid);
    if (!pw || homeDir.isEmpty()) return std::nullopt;
    const QString program = QStandardPaths::findExecutable(cmd.first());
    if (program.isEmpty()) return std::nullopt;
    QProcess p;
    p.setProcessEnvironment(sessionEnvironment(homeDir, rundir, extraEnv));
    if (const auto drop = dropToUser(uid, pw->pw_gid)) p.setChildProcessModifier(drop);
    return tools::runToEnd(p, program, cmd.mid(1), timeoutMs);
}

void runAsUserAsync(uint uid, const QString &rundir, const QStringList &cmd, int timeoutMs,
                    std::function<void(bool ok)> done) {
    const passwd *pw = ::getpwuid(uid);
    const QString homeDir = home(uid);
    const QString program = cmd.isEmpty() ? QString() : QStandardPaths::findExecutable(cmd.first());
    if (!pw || homeDir.isEmpty() || program.isEmpty()) {
        QTimer::singleShot(0, [done] { done(false); });
        return;
    }
    auto *p = new QProcess(
        QCoreApplication::instance()); // the app owns it: stopping the service while a tool runs frees (and kills) it
    auto finished = std::make_shared<bool>(false);
    auto finish = [p, finished, done](bool ok) {
        if (*finished) return;
        *finished = true;
        p->deleteLater();
        done(ok);
    };
    p->setProcessEnvironment(sessionEnvironment(homeDir, rundir, {}));
    p->setStandardInputFile(QProcess::nullDevice());
    p->setProcessChannelMode(QProcess::MergedChannels);
    if (const auto drop = dropToUser(uid, pw->pw_gid)) p->setChildProcessModifier(drop);
    QObject::connect(p, &QProcess::readyRead, p, [p] { p->readAll(); }); // never let a full pipe hold it up
    QObject::connect(p, &QProcess::finished, p, [p, finish](int code, QProcess::ExitStatus st) {
        finish(st == QProcess::NormalExit && code == 0);
    });
    QObject::connect(p, &QProcess::errorOccurred, p, [finish](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) finish(false);
    });
    QTimer::singleShot(timeoutMs, p, [p, finish] {
        if (p->state() != QProcess::NotRunning) p->kill();
        finish(false);
    });
    p->start(program, cmd.mid(1));
}

std::optional<tools::Output> hyprctl(uint uid, const QString &rundir, const QStringList &args) {
    const auto sig = hyprSignature(rundir);
    if (!sig) return std::nullopt;
    return runAsUser(uid, rundir, QStringList{QStringLiteral("hyprctl")} + args,
                     {QStringLiteral("HYPRLAND_INSTANCE_SIGNATURE=") + *sig});
}

} // namespace session
