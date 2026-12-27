#include "tuning/chargelimit.h"

#include "base/config.h"
#include "base/failure.h"
#include "base/jsonutil.h"
#include "base/timestamp.h"
#include "hardware/settings.h"
#include "hardware/sysfs.h"
#include "tuning/profiles.h"
#include "tuning/stability.h"

#include <QCoreApplication>
#include <QTimer>

// The battery charge limit: the user's own limit, put back at every boot, and "charge to 100% once", which lifts the
// limit for one full charge and then puts the normal limit back. The override lives in config (`charge_full_once`) so
// every path that re-applies settings (boot, resume, charger plug and unplug, Stability mode) keeps 100% while it is
// active. A watcher ends it when the battery is full, or after 24 hours at the latest.
namespace chargeLimit {

namespace {

constexpr int MAX_HOURS = 24;

const Setting &limitSetting() {
    const Setting *s = settings::find(QStringLiteral("charge_limit"));
    if (!s->available()) throw Failure{QStringLiteral("this laptop doesn't support a battery charge limit")};
    return *s;
}

// The limit to go back to: Stability mode's, if it manages the charge limit.
qint64 normalLimit(const std::optional<QJsonObject> &o) {
    if (stability::isOn()) {
        const QJsonObject item = stability::settingsConfig()["items"].toObject()["charge_limit"].toObject();
        if (item["enabled"].toBool()) return static_cast<qint64>(item["value"].toDouble());
    }
    const double restore = o ? (*o)["restore"].toDouble() : 0;
    return restore != 0 ? static_cast<qint64>(restore) : 100;
}

} // namespace

std::optional<QJsonObject> fullOnceActive() {
    const QJsonValue o = config::get().value(QStringLiteral("charge_full_once"));
    return o.isObject() ? std::optional<QJsonObject>(o.toObject()) : std::nullopt;
}

QJsonObject fullOnceState() {
    const auto o = fullOnceActive();
    const auto bat = sysfs::battery();
    bool available = true;
    try {
        limitSetting();
    } catch (const Failure &) {
        available = false;
    }
    const auto pct = bat ? sysfs::readInt(*bat + QStringLiteral("/capacity")) : std::nullopt;
    const QJsonValue last = config::get().value(QStringLiteral("charge_full_once_last"));
    return {{"available", available},
            {"active", o.has_value()},
            {"since", o ? (*o)["since"] : QJsonValue(QJsonValue::Null)},
            {"until", o ? (*o)["until"] : QJsonValue(QJsonValue::Null)},
            {"back_to", o ? QJsonValue(normalLimit(o)) : QJsonValue(QJsonValue::Null)},
            {"percent", json::orNull(pct)},
            {"last", json::orNull(last)}};
}

QJsonObject startFullOnce() {
    const Setting &s = limitSetting();
    auto o = fullOnceActive();
    if (!o)
        o = QJsonObject{
            {"since", timestamp::now()}, {"until", timestamp::now() + MAX_HOURS * 3600}, {"restore", s.get()}};
    s.set(100);
    config::update({{"charge_full_once", *o}});
    return fullOnceState();
}

QJsonObject stopFullOnce(const QString &reason, bool restore) {
    const auto o = fullOnceActive();
    if (!o) return fullOnceState();
    config::update({{"charge_full_once", QJsonValue::Null},
                    {"charge_full_once_last", QJsonObject{{"reason", reason}, {"at", timestamp::now()}}}});
    if (restore) {
        try {
            limitSetting().set(static_cast<double>(normalLimit(o)));
        } catch (const Failure &) {
        } catch (const SettingError &) {
        }
    }
    return fullOnceState();
}

// Re-apply the charge limit the user last set directly (Battery & Display page) or via a profile: it "sticks" like the
// fan mode and keyboard colours. Called at every boot and resume. An active "charge to 100% once", or Stability mode
// managing its own limit, already take care of it.
QJsonObject enforceBootLimit() {
    const Setting *s;
    try {
        s = &limitSetting();
    } catch (const Failure &) {
        return {};
    }
    if (fullOnceActive()) return {};
    if (stability::isOn() &&
        stability::settingsConfig()["items"].toObject()["charge_limit"].toObject()["enabled"].toBool())
        return {};
    const QJsonValue stored = config::get().value(QStringLiteral("charge_limit_boot"));
    if (stored.isNull() || stored.isUndefined()) return {};
    QJsonValue value;
    try {
        value = profiles::resolve(QStringLiteral("charge_limit"), stored).first;
    } catch (const profiles::Skip &) {
        return {};
    }
    try {
        s->set(value);
        return {{"charge_limit", "ok"}};
    } catch (const SettingError &e) {
        return {{"charge_limit", e.message}};
    }
}

// End the override when the battery is full or the time is up.
QString tick() {
    const auto o = fullOnceActive();
    if (!o) return {};
    const auto bat = sysfs::battery();
    const auto pct = bat ? sysfs::readInt(*bat + QStringLiteral("/capacity")) : std::nullopt;
    const auto status = bat ? sysfs::read(*bat + QStringLiteral("/status")) : std::nullopt;
    if (pct && (*pct >= 100 || (*pct >= 99 && status &&
                                (*status == QLatin1String("Full") || *status == QLatin1String("Not charging"))))) {
        stopFullOnce(QStringLiteral("full"));
        return QStringLiteral("full");
    }
    if (timestamp::now() >= (*o)["until"].toDouble()) {
        stopFullOnce(QStringLiteral("timeout"));
        return QStringLiteral("timeout");
    }
    return {};
}

void startWatcher(double everySeconds) {
    auto *timer = new QTimer(qApp);
    timer->setInterval(static_cast<int>(everySeconds * 1000));
    QObject::connect(timer, &QTimer::timeout, [] {
        try {
            tick();
        } catch (...) {
        }
    });
    timer->start();
}

} // namespace chargeLimit
