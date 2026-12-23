#include "inhibitor.h"

#include <QDBusConnection>
#include <QDBusMessage>

SleepInhibitor::SleepInhibitor(const QString &reason) {
    QDBusMessage call = QDBusMessage::createMethodCall(
        QStringLiteral("org.freedesktop.login1"), QStringLiteral("/org/freedesktop/login1"),
        QStringLiteral("org.freedesktop.login1.Manager"), QStringLiteral("Inhibit"));
    call << QStringLiteral("sleep") << QStringLiteral("CoolPilot") << reason << QStringLiteral("block");
    // Runs on the working thread, so a slow answer holds nothing up.
    const QDBusMessage reply = QDBusConnection::systemBus().call(call, QDBus::Block, 2000);
    if (reply.type() == QDBusMessage::ReplyMessage && !reply.arguments().isEmpty())
        m_descriptor = qvariant_cast<QDBusUnixFileDescriptor>(reply.arguments().first());
}
