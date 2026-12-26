// coolpilotd: the CoolPilot service. Phase 2b: the socket, the caller check, settings, sensors, fans, keyboard and GPU readings.
// The Python service stays in charge of the hardware until phase 3. This one is not installed and has no unit files.
#include "config.h"
#include "server.h"
#include "sysfs.h"

#include <QCoreApplication>
#include <QSocketNotifier>
#include <cstdio>
#include <pwd.h>
#include <sys/socket.h>
#include <unistd.h>
#include <csignal>

static int g_pipe[2] = {-1, -1};

static void onSignal(int) {
    const char c = 1;
    [[maybe_unused]] const ssize_t n = ::write(g_pipe[1], &c, 1);
}

static QString env(const char *name, const QString &fallback = {}) {
    const QByteArray v = qgetenv(name);
    return v.isEmpty() ? fallback : QString::fromLocal8Bit(v);
}

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);

    sysfs::setRoot(env("COOLPILOT_SYSFS_ROOT", QStringLiteral("/")));
    config::setDir(env("COOLPILOT_CONFIG_DIR", QStringLiteral("/etc/coolpilot")));

    // The user CoolPilot was installed for: COOLPILOT_USER, else who ran sudo, else whoever runs this.
    QString user = env("COOLPILOT_USER", env("SUDO_USER"));
    uint allowed = ::geteuid();
    if (user.isEmpty()) {
        if (const passwd *pw = ::getpwuid(::geteuid())) user = QString::fromLocal8Bit(pw->pw_name);
    } else if (const passwd *pw = ::getpwnam(user.toLocal8Bit().constData())) {
        allowed = pw->pw_uid;
    } else {
        allowed = static_cast<uint>(-1);  // a name that doesn't exist: only root
    }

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
    std::fprintf(stderr, "coolpilotd %s listening\n", SERVICE_VERSION);
    return app.exec();
}
