#pragma once

#include <QJsonValue>
#include <QObject>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

class Client;

// What the Dashboard page shows, and what its buttons do. Same data, same intervals and same words as
// frontend/src/features/dashboard/DashboardPage.tsx. Nothing is asked while the window can't be seen or
// another page is open: a sleeping window costs the service nothing.
class Dashboard : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool online READ online NOTIFY onlineChanged)
    Q_PROPERTY(QString error READ error NOTIFY onlineChanged)
    Q_PROPERTY(QVariantMap sensors READ sensors NOTIFY sensorsChanged)
    // The last 90 readings, for the sparklines.
    Q_PROPERTY(QVariantList cpuTemp READ cpuTemp NOTIFY sensorsChanged)
    Q_PROPERTY(QVariantList gpuWatts READ gpuWatts NOTIFY sensorsChanged)
    Q_PROPERTY(QVariantList batteryWatts READ batteryWatts NOTIFY sensorsChanged)
    Q_PROPERTY(QVariantList ramPercent READ ramPercent NOTIFY sensorsChanged)
    Q_PROPERTY(bool stability READ stability NOTIFY profilesChanged)
    Q_PROPERTY(QString activeProfile READ activeProfile NOTIFY profilesChanged)
    Q_PROPERTY(QVariantList conflicts READ conflicts NOTIFY conflictsChanged)
    Q_PROPERTY(QVariantMap crash READ crash NOTIFY crashChanged)       // empty when there is nothing new
    Q_PROPERTY(QVariantMap fullOnce READ fullOnce NOTIFY fullOnceChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(bool seen READ seen WRITE setSeen)
    Q_PROPERTY(bool pageShown READ pageShown WRITE setPageShown)

public:
    explicit Dashboard(Client *client, QObject *parent = nullptr);

    bool online() const { return m_online; }
    QString error() const { return m_error; }
    QVariantMap sensors() const { return m_sensors; }
    QVariantList cpuTemp() const { return m_cpuTemp; }
    QVariantList gpuWatts() const { return m_gpuWatts; }
    QVariantList batteryWatts() const { return m_batteryWatts; }
    QVariantList ramPercent() const { return m_ramPercent; }
    bool stability() const { return m_stability; }
    QString activeProfile() const { return m_activeProfile; }
    QVariantList conflicts() const { return m_conflicts; }
    QVariantMap crash() const { return m_crash; }
    QVariantMap fullOnce() const { return m_fullOnce; }
    bool busy() const { return m_busy; }

    bool seen() const { return m_seen; }
    bool pageShown() const { return m_shown; }
    void setSeen(bool seen);          // the window can be seen (set by main.cpp)
    void setPageShown(bool shown);    // the Dashboard is the open page

    Q_INVOKABLE void toggleStability();
    Q_INVOKABLE void applyProfile(const QString &name);
    Q_INVOKABLE void factoryReset(bool deleteProfiles);
    Q_INVOKABLE void dismissCrash();
    Q_INVOKABLE void setFullOnce(bool enabled);

signals:
    void onlineChanged();
    void sensorsChanged();
    void profilesChanged();
    void conflictsChanged();
    void crashChanged();
    void fullOnceChanged();
    void busyChanged();
    void notify(const QString &text, const QString &kind); // kind: "good" or "bad"
    void resetFinished();

private:
    void update();
    void refreshSensors();
    void refreshProfiles();
    void refreshConflicts();
    void refreshCrashes();
    void refreshFullOnce();
    void reached(bool ok, const QString &error);
    void setBusy(bool busy);
    bool failed(const QString &error);   // tells the user about an error, if there is one
    static void keep(QVariantList &list, const QJsonValue &value);

    Client *m_client;
    bool m_seen = false, m_shown = false, m_active = false;
    bool m_online = true, m_busy = false;
    int m_failures = 0;
    QString m_error;
    QTimer m_sensorsTimer, m_profilesTimer, m_fullOnceTimer, m_conflictsTimer, m_crashesTimer;
    bool m_sensorsBusy = false;
    QVariantMap m_sensors, m_crash, m_fullOnce;
    QVariantList m_cpuTemp, m_gpuWatts, m_batteryWatts, m_ramPercent, m_conflicts;
    bool m_stability = false;
    QString m_activeProfile;
};
