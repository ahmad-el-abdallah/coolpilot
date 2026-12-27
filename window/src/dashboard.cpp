#include "dashboard.h"

#include "client.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>
#include <QUrl>

#include <cmath>

namespace {

constexpr int HISTORY = 90;
constexpr qint64 RECENT_CRASH = 7 * 86400;

// What the service says it did with each setting: what really failed, and what is only a note
// ("ok: limited to 65W on battery", "skipped: fixed at 0W by firmware on battery").
struct Summary {
    QStringList failed, notes;
};

Summary summarize(const QJsonObject &results) {
    Summary s;
    for (auto it = results.begin(); it != results.end(); ++it) {
        const QString v = it.value().toString();
        if (v == QLatin1String("ok") || v == QLatin1String("not supported")) continue;
        if (v.startsWith(QLatin1String("ok:")) || v.startsWith(QLatin1String("skipped"))) {
            QString note = v;
            note.remove(QRegularExpression(QStringLiteral("^ok: ")))
                .remove(QRegularExpression(QStringLiteral("^skipped: ")));
            s.notes << it.key() + QStringLiteral(": ") + note;
        } else {
            s.failed << it.key() + QStringLiteral(": ") + v;
        }
    }
    return s;
}

QString localTime(qint64 seconds, const QString &format) {
    return QLocale().toString(QDateTime::fromSecsSinceEpoch(seconds), format);
}

} // namespace

Dashboard::Dashboard(Client *client, QObject *parent) : QObject(parent), m_client(client) {
    const struct {
        QTimer *timer;
        int ms;
        void (Dashboard::*refresh)();
    } polls[] = {
        {&m_sensorsTimer, 1500, &Dashboard::refreshSensors},
        {&m_profilesTimer, 5000, &Dashboard::refreshProfiles},
        {&m_fullOnceTimer, 20000, &Dashboard::refreshFullOnce},
        {&m_conflictsTimer, 60000, &Dashboard::refreshConflicts},
        {&m_crashesTimer, 120000, &Dashboard::refreshCrashes},
    };
    for (const auto &poll : polls) {
        poll.timer->setInterval(poll.ms);
        connect(poll.timer, &QTimer::timeout, this, poll.refresh);
    }
}

void Dashboard::setSeen(bool seen) {
    m_seen = seen;
    update();
}

void Dashboard::setPageShown(bool shown) {
    m_shown = shown;
    update();
}

// Everything is asked at once when the page comes into view, and by its own clock while it stays.
void Dashboard::update() {
    const bool active = m_seen && m_shown;
    if (active == m_active) return;
    m_active = active;
    for (QTimer *timer : {&m_sensorsTimer, &m_profilesTimer, &m_fullOnceTimer, &m_conflictsTimer, &m_crashesTimer}) {
        if (active)
            timer->start();
        else
            timer->stop();
    }
    if (active) {
        refreshSensors();
        refreshProfiles();
        refreshFullOnce();
        refreshConflicts();
        refreshCrashes();
    }
}

// A few failures in a row, not one: the service may be busy for a moment.
void Dashboard::reached(bool ok, const QString &error) {
    if (ok) {
        m_failures = 0;
        if (!m_online || !m_error.isEmpty()) {
            m_online = true;
            m_error.clear();
            emit onlineChanged();
        }
    } else if (++m_failures >= 2 && (m_online || m_error != error)) {
        m_online = false;
        m_error = error;
        emit onlineChanged();
    }
}

void Dashboard::keep(QVariantList &list, const QJsonValue &value) {
    list.append(value.isDouble() ? value.toDouble() : 0.0);
    while (list.size() > HISTORY) list.removeFirst();
}

void Dashboard::refreshSensors() {
    if (m_sensorsBusy) return; // never stack requests behind a slow one
    m_sensorsBusy = true;
    m_client->get(QStringLiteral("/sensors"), this, [this](const QJsonValue &data, const QString &error) {
        m_sensorsBusy = false;
        reached(error.isEmpty(), error);
        if (!error.isEmpty()) return;
        const QJsonObject s = data.toObject();
        m_sensors = s.toVariantMap();
        keep(m_cpuTemp, s["cpu"]["temp"]);
        keep(m_gpuWatts, s["gpu"]["watts"]);
        keep(m_batteryWatts, s["battery"]["watts"]);
        const double used = s["ram"]["used_gb"].toDouble(-1), total = s["ram"]["total_gb"].toDouble(-1);
        keep(m_ramPercent, used >= 0 && total > 0 ? QJsonValue(used / total * 100) : QJsonValue());
        emit sensorsChanged();
    });
}

void Dashboard::refreshProfiles() {
    m_client->get(QStringLiteral("/profiles"), this, [this](const QJsonValue &data, const QString &error) {
        reached(error.isEmpty(), error);
        if (!error.isEmpty()) return;
        const QJsonObject config = data["config"].toObject();
        const bool stability = config["stability_on"].toBool();
        const QString active = config["active_profile"].toString();
        if (stability != m_stability || active != m_activeProfile) {
            m_stability = stability;
            m_activeProfile = active;
            emit profilesChanged();
        }
    });
}

void Dashboard::refreshConflicts() {
    m_client->get(QStringLiteral("/system"), this, [this](const QJsonValue &data, const QString &error) {
        if (!error.isEmpty()) return;
        const QVariantList list = data["conflicts"].toArray().toVariantList();
        if (list != m_conflicts) {
            m_conflicts = list;
            emit conflictsChanged();
        }
    });
}

void Dashboard::refreshCrashes() {
    m_client->get(QStringLiteral("/blackbox/crashes"), this, [this](const QJsonValue &data, const QString &error) {
        if (!error.isEmpty()) return;
        const QJsonArray crashes = data["crashes"].toArray();
        QVariantMap crash;
        if (!crashes.isEmpty()) {
            const QJsonObject last = crashes.first().toObject();
            const qint64 end = qint64(last["end"].toDouble());
            if (last["boot"].toString() != data["seen"].toString() &&
                QDateTime::currentSecsSinceEpoch() - end < RECENT_CRASH) {
                const double minutes = last["minutes"].toDouble();
                crash = {{"boot", last["boot"].toString()},
                         {"when", localTime(end, QStringLiteral("ddd HH:mm"))},
                         {"after", minutes < 60 ? QStringLiteral("%1 min").arg(std::lround(minutes))
                                                : QStringLiteral("%1 h").arg(minutes / 60, 0, 'f', 1)},
                         {"recorded", last["recorded"].toBool()}};
            }
        }
        if (crash != m_crash) {
            m_crash = crash;
            emit crashChanged();
        }
    });
}

void Dashboard::refreshFullOnce() {
    m_client->get(QStringLiteral("/battery/full-once"), this, [this](const QJsonValue &data, const QString &error) {
        if (!error.isEmpty()) return;
        const QVariantMap state = data.toObject().toVariantMap();
        if (state != m_fullOnce) {
            m_fullOnce = state;
            emit fullOnceChanged();
        }
    });
}

void Dashboard::setBusy(bool busy) {
    if (busy != m_busy) {
        m_busy = busy;
        emit busyChanged();
    }
}

bool Dashboard::failed(const QString &error) {
    if (!error.isEmpty()) emit notify(error, QStringLiteral("bad"));
    return !error.isEmpty();
}

void Dashboard::toggleStability() {
    setBusy(true);
    const bool was = m_stability;
    m_client->post(QStringLiteral("/stability"), {{"enabled", !was}}, this,
                   [this, was](const QJsonValue &data, const QString &error) {
                       setBusy(false);
                       if (failed(error)) return;
                       const Summary s = summarize(data["results"].toObject());
                       const QString done = was ? QStringLiteral("Stability mode off — previous settings restored")
                                                : QStringLiteral("Stability mode on");
                       if (!s.failed.isEmpty())
                           emit notify(QStringLiteral("Some settings failed: ") + s.failed.join(QStringLiteral("; ")),
                                       QStringLiteral("bad"));
                       else
                           emit notify(s.notes.isEmpty() ? done
                                                         : done + QStringLiteral(" (") +
                                                               s.notes.join(QStringLiteral("; ")) + QLatin1Char(')'),
                                       QStringLiteral("good"));
                       refreshProfiles();
                   });
}

void Dashboard::applyProfile(const QString &name) {
    const QString path =
        QStringLiteral("/profiles/") + QString::fromLatin1(QUrl::toPercentEncoding(name)) + QStringLiteral("/apply");
    m_client->post(path, {}, this, [this, name](const QJsonValue &, const QString &error) {
        if (failed(error)) return;
        emit notify(name == QLatin1String("Gaming")
                        ? QStringLiteral("Gaming mode on%1. It runs hot: keep the laptop still on a desk.")
                              .arg(m_stability ? QStringLiteral(" — Stability mode is now off") : QString())
                        : QStringLiteral("%1 applied").arg(name),
                    QStringLiteral("good"));
        refreshProfiles();
    });
}

void Dashboard::factoryReset(bool deleteProfiles) {
    setBusy(true);
    m_client->post(QStringLiteral("/reset"), {{"delete_profiles", deleteProfiles}}, this,
                   [this](const QJsonValue &data, const QString &error) {
                       setBusy(false);
                       if (failed(error)) return;
                       const Summary s = summarize(data["results"].toObject());
                       emit notify(s.failed.isEmpty() ? QStringLiteral("Everything is back to factory default")
                                                      : QStringLiteral("Reset, but some settings failed: ") +
                                                            s.failed.join(QStringLiteral("; ")),
                                   s.failed.isEmpty() ? QStringLiteral("good") : QStringLiteral("bad"));
                       emit resetFinished();
                       refreshProfiles();
                   });
}

void Dashboard::dismissCrash() {
    const QString boot = m_crash.value(QStringLiteral("boot")).toString();
    m_client->post(QStringLiteral("/blackbox/seen"), {{"boot", boot}}, this,
                   [this](const QJsonValue &, const QString &) { refreshCrashes(); });
}

void Dashboard::setFullOnce(bool enabled) {
    m_client->post(QStringLiteral("/battery/full-once"), {{"enabled", enabled}}, this,
                   [this, enabled](const QJsonValue &data, const QString &error) {
                       if (failed(error)) {
                           refreshFullOnce();
                           return;
                       }
                       m_fullOnce = data.toObject().toVariantMap();
                       emit fullOnceChanged();
                       emit notify(enabled ? QStringLiteral("Charging to 100% — goes back to %1% when full")
                                                 .arg(m_fullOnce.value(QStringLiteral("back_to")).toInt())
                                           : QStringLiteral("Back to the normal charge limit"),
                                   QStringLiteral("good"));
                   });
}
