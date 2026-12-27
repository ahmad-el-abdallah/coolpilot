#include "docker/daemon.h"

#include "base/jsonutil.h"
#include "base/tools.h"

#include <QJsonObject>

namespace docker {

namespace {

QString initSystem() {
    if (tools::onPath(QStringLiteral("systemctl"))) return QStringLiteral("systemd");
    if (tools::onPath(QStringLiteral("rc-service"))) return QStringLiteral("openrc");
    return {};
}

QString runOut(const QString &program, const QStringList &args, int timeoutMs) {
    const auto o = tools::runSeparate(program, args, timeoutMs);
    return o ? o->out : QString();
}

} // namespace

QJsonObject daemonState() {
    const QString init = initSystem();
    bool running = false, socketActive = false, enabled = false;
    if (init == QLatin1String("systemd")) {
        auto q = [](const char *verb, const char *unit) {
            return runOut(QStringLiteral("systemctl"), {QLatin1String(verb), QLatin1String(unit)}, 5000).trimmed();
        };
        running = q("is-active", "docker") == QLatin1String("active");
        socketActive = q("is-active", "docker.socket") == QLatin1String("active");
        enabled = q("is-enabled", "docker") == QLatin1String("enabled") ||
                  q("is-enabled", "docker.socket") == QLatin1String("enabled"); // at boot, or through its socket
    } else if (init == QLatin1String("openrc")) {
        running = runOut(QStringLiteral("rc-service"), {QStringLiteral("docker"), QStringLiteral("status")}, 5000)
                      .contains(QLatin1String("started"));
        enabled = runOut(QStringLiteral("rc-update"), {QStringLiteral("show"), QStringLiteral("default")}, 5000)
                      .contains(QLatin1String("docker"));
    }
    return {
        {"running", running}, {"socket_active", socketActive}, {"enabled", enabled}, {"init", json::nullIfEmpty(init)}};
}

// start/stop act now; enable/disable control start-at-boot. docker.socket goes along (left enabled, a `docker` call
// after boot would start the daemon again; left running, stopping the service would be undone at once) but is
// best-effort: some distros have no such unit.
QString daemonControl(const QString &action) {
    const QString init = initSystem();
    if (init.isEmpty()) return QStringLiteral("No supported init system found");
    QList<QStringList> cmds;
    if (init == QLatin1String("systemd")) {
        auto c = [&](const char *verb, const char *unit) {
            return QStringList{QStringLiteral("systemctl"), QLatin1String(verb), QLatin1String(unit)};
        };
        if (action == QLatin1String("start")) cmds = {c("start", "docker.socket"), c("start", "docker")};
        if (action == QLatin1String("stop")) cmds = {c("stop", "docker"), c("stop", "docker.socket")};
        if (action == QLatin1String("enable")) cmds = {c("enable", "docker"), c("enable", "docker.socket")};
        if (action == QLatin1String("disable")) cmds = {c("disable", "docker"), c("disable", "docker.socket")};
    } else {
        if (action == QLatin1String("start")) cmds = {{"rc-service", "docker", "start"}};
        if (action == QLatin1String("stop")) cmds = {{"rc-service", "docker", "stop"}};
        if (action == QLatin1String("enable")) cmds = {{"rc-update", "add", "docker", "default"}};
        if (action == QLatin1String("disable")) cmds = {{"rc-update", "del", "docker", "default"}};
    }
    for (const QStringList &cmd : cmds) {
        const bool optional = cmd.last() == QLatin1String("docker.socket");
        const auto o = tools::runSeparate(cmd.first(), cmd.mid(1), 30000);
        if (!o) {
            if (optional) continue;
            return QStringLiteral("Docker %1 failed: %2 did not run").arg(action, cmd.first());
        }
        if (o->exitCode != 0 && !optional)
            return QStringLiteral("Docker %1 failed: %2").arg(action, (o->err.isEmpty() ? o->out : o->err).trimmed());
    }
    return {};
}

} // namespace docker
