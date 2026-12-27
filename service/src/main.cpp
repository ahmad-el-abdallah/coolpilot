// coolpilotd: the CoolPilot service. Without arguments it answers on its socket until it is stopped; with --apply it
// puts the saved settings on the hardware once and ends (the boot, resume and mode-change units).

#include "base/config.h"
#include "desktop/session.h"
#include "displays/monitors.h"
#include "hardware/sysfs.h"
#include "records/blackbox.h"
#include "records/crashdiag.h"
#include "server.h"
#include "tuning/chargelimit.h"
#include "tuning/profiles.h"

#include <QCoreApplication>
#include <QJsonDocument>
#include <QSocketNotifier>

#include <csignal>
#include <cstdio>
#include <pwd.h>
#include <sys/socket.h>
#include <unistd.h>

namespace {

int g_pipe[2] = {-1, -1};

void onSignal(int) {
    const char c = 1;
    [[maybe_unused]] const ssize_t n = ::write(g_pipe[1], &c, 1);
}

QString env(const char *name, const QString &fallback = {}) {
    const QByteArray v = qgetenv(name);
    return v.isEmpty() ? fallback : QString::fromLocal8Bit(v);
}

} // namespace

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);

    sysfs::setRoot(env("COOLPILOT_SYSFS_ROOT", QStringLiteral("/")));
    session::setRunUser(env("COOLPILOT_RUN_USER", QStringLiteral("/run/user")));
    config::setDir(env("COOLPILOT_CONFIG_DIR", QStringLiteral("/etc/coolpilot")));

    // `--apply [--reapply]`: what the boot and resume units run. It puts the saved choices back and exits; it never
    // touches the socket.
    if (app.arguments().contains(QStringLiteral("--apply"))) {
        const QJsonObject results = profiles::applyBoot(app.arguments().contains(QStringLiteral("--reapply")));
        std::puts(results.isEmpty() ? "no profile to apply"
                                    : QJsonDocument(results).toJson(QJsonDocument::Indented).constData());
        for (auto it = results.begin(); it != results.end(); ++it)
            if (!profiles::isOk(it.value().toString())) return 1;
        return 0;
    }

    // The user CoolPilot was installed for: COOLPILOT_USER, else who ran sudo, else whoever runs this.
    QString user = env("COOLPILOT_USER", env("SUDO_USER"));
    uint allowed = ::geteuid();
    if (user.isEmpty()) {
        if (const passwd *pw = ::getpwuid(::geteuid())) user = QString::fromLocal8Bit(pw->pw_name);
    } else if (const passwd *pw = ::getpwnam(user.toLocal8Bit().constData())) {
        allowed = pw->pw_uid;
    } else {
        allowed = static_cast<uint>(-1); // a name that doesn't exist: only root
    }

    // ~/crashdiag belongs to that user (COOLPILOT_DIAG_DIR moves it)
    QString home;
    if (const passwd *pw = ::getpwuid(allowed)) home = QString::fromLocal8Bit(pw->pw_dir);
    crashdiag::configure(env("COOLPILOT_DIAG_DIR", home.isEmpty() ? QString() : home + QStringLiteral("/crashdiag")),
                         user, allowed, home);

    Server server(env("COOLPILOT_SOCKET", QStringLiteral("/run/coolpilot/socket")), allowed);
    QString why;
    if (!server.listen(&why)) {
        std::fprintf(stderr, "coolpilotd: cannot listen: %s\n", qPrintable(why));
        return 1;
    }

    // SIGTERM and SIGINT end the program the normal way (the socket file is removed)
    if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, g_pipe) == 0) {
        auto *notifier = new QSocketNotifier(g_pipe[0], QSocketNotifier::Read, &app);
        QObject::connect(notifier, &QSocketNotifier::activated, &app, [] { QCoreApplication::quit(); });
        struct sigaction sa{};
        sa.sa_handler = onSignal;
        sigaction(SIGTERM, &sa, nullptr);
        sigaction(SIGINT, &sa, nullptr);
    }
    bool intervalOk = false;
    const double every = env("COOLPILOT_CHARGE_CHECK_INTERVAL", QStringLiteral("30")).toDouble(&intervalOk);
    chargeLimit::startWatcher(intervalOk && every > 0 ? every : 30);
    bool blackboxOk = false;
    const double blackboxEvery = env("COOLPILOT_BLACKBOX_INTERVAL", QStringLiteral("2")).toDouble(&blackboxOk);
    blackbox::configure(env("COOLPILOT_DATA_DIR", QStringLiteral("/var/lib/coolpilot")),
                        blackboxOk && blackboxEvery > 0 ? blackboxEvery : 2);
    blackbox::start();
    bool watchOk = false;
    const double watchEvery = env("COOLPILOT_DISPLAY_WATCH_INTERVAL", QStringLiteral("3")).toDouble(&watchOk);
    monitors::startWatcher(watchOk && watchEvery > 0
                               ? watchEvery
                               : 3); // puts the display arrangement back when a monitor is plugged in or out
    std::fprintf(stderr, "coolpilotd %s listening\n", SERVICE_VERSION);
    const int code = app.exec();
    blackbox::markCleanShutdown(); // stopped by the init system (or Ctrl+C): this boot ended cleanly
    return code;
}
