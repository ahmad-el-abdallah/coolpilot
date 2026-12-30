#include "drives.h"

#include "disks.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusUnixFileDescriptor>
#include <QDir>
#include <QFile>
#include <QJsonObject>
#include <QMap>

#include <fcntl.h>
#include <memory>
#include <unistd.h>

using Properties = QMap<QString, QVariantMap>;
using Objects = QMap<QDBusObjectPath, Properties>;
Q_DECLARE_METATYPE(Properties)
Q_DECLARE_METATYPE(Objects)

namespace drives {
namespace {

const QString SERVICE = QStringLiteral("org.freedesktop.UDisks2");
constexpr int PASSWORD_WAIT_MS = 5 * 60 * 1000; // the question waits for a person

QDBusMessage call(const QString &object, const char *interface, const char *method) {
    QDBusMessage m = QDBusMessage::createMethodCall(SERVICE, object, SERVICE + '.' + QLatin1String(interface),
                                                    QLatin1String(method));
    m.setInteractiveAuthorizationAllowed(true);
    return m;
}

qint64 queueNumber(const QString &disk, const char *what) {
    QFile f("/sys/class/block/" + disk + "/queue/" + QLatin1String(what));
    return f.open(QIODevice::ReadOnly) ? f.readAll().trimmed().toLongLong() : 0;
}

// Paths arrive as bytes with a zero at the end.
QString path(const QVariant &bytes) {
    QByteArray b = bytes.toByteArray();
    if (b.endsWith('\0')) b.chop(1);
    return QFile::decodeName(b);
}

QList<QByteArray> byteArrays(const QVariant &v) { return qdbus_cast<QList<QByteArray>>(v); }

QString plainWords(const QDBusError &e) {
    const QString name = e.name();
    if (name.contains("NotAuthorized")) return "The password was not given, so the drive stays closed.";
    if (name.contains("DeviceBusy")) return "The drive is in use. Close the programs and folders that use it.";
    if (e.type() == QDBusError::ServiceUnknown) return "UDisks2 isn't running. It is what opens drives.";
    if (e.type() == QDBusError::Disconnected || e.type() == QDBusError::NoServer)
        return "The system's message bus can't be reached, and drives are opened through it.";
    return e.message();
}

} // namespace

QJsonObject Drive::toJson() const {
    const char *chance = system                            ? "none"
                         : media == "ssd"                  ? (trim ? "poor" : "uncertain")
                         : trim /* a shingled hard disk */ ? "uncertain"
                                                           : "good";
    return {{"id", id},       {"name", name},    {"size", size},     {"media", media},
            {"usb", usb},     {"trim", trim},    {"system", system}, {"mounted", !mounted.isEmpty()},
            {"parts", parts}, {"chance", chance}};
}

QList<Drive> list(QString *error) {
    qDBusRegisterMetaType<Properties>();
    qDBusRegisterMetaType<Objects>();
    const QDBusMessage ask = QDBusMessage::createMethodCall(SERVICE, "/org/freedesktop/UDisks2",
                                                            "org.freedesktop.DBus.ObjectManager", "GetManagedObjects");
    const QDBusMessage reply = QDBusConnection::systemBus().call(ask, QDBus::Block, 10000);
    if (reply.type() != QDBusMessage::ReplyMessage) {
        *error = plainWords(QDBusError(reply));
        return {};
    }
    const Objects objects = qdbus_cast<Objects>(reply.arguments().value(0));
    QSet<QString> system;
    for (const QByteArray &folder : {QByteArray("/"), QByteArray("/boot"), QByteArray("/usr"), QByteArray("/var"),
                                     QFile::encodeName(QDir::homePath())})
        system += disksOf(folder);

    QList<Drive> all;
    QHash<QString, int> byId;
    for (auto it = objects.begin(); it != objects.end(); ++it) { // the disks themselves
        const QVariantMap block = it->value(SERVICE + ".Block");
        const QString drivePath = block.value("Drive").value<QDBusObjectPath>().path();
        if (block.isEmpty() || it->contains(SERVICE + ".Partition") || drivePath.size() < 2) continue;
        const QVariantMap info = objects.value(QDBusObjectPath(drivePath)).value(SERVICE + ".Drive");
        const qint64 size = block.value("Size").toLongLong();
        if (size <= 0 || info.value("Optical").toBool()) continue; // an empty card reader has no size
        Drive d;
        d.id = path(block.value("Device")).section('/', -1);
        d.object = it.key().path();
        d.name = QStringList{info.value("Vendor").toString(), info.value("Model").toString()}.join(' ').simplified();
        d.serial = info.value("Serial").toString();
        d.size = size;
        d.usb = info.value("ConnectionBus").toString() == "usb";
        d.trim = queueNumber(d.id, "discard_max_bytes") > 0;
        d.media = d.usb && info.value("MediaRemovable").toBool() ? "flash"
                  : queueNumber(d.id, "rotational") == 1         ? "hdd"
                                                                 : "ssd";
        d.system = system.contains(d.id);
        byId.insert(d.id, int(all.size()));
        all << d;
    }
    for (auto it = objects.begin(); it != objects.end(); ++it) { // what is on them
        const QVariantMap block = it->value(SERVICE + ".Block");
        if (block.isEmpty()) continue;
        const QString name = path(block.value("Device")).section('/', -1);
        const QSet<QString> disks = disksUnder(name);
        const bool whole = byId.contains(name);
        if (disks.size() != 1 || !byId.contains(*disks.begin())) continue;
        if (whole && !it->contains(SERVICE + ".Filesystem")) continue;
        Drive &d = all[byId.value(*disks.begin())];
        const QList<QByteArray> mounts = byteArrays(it->value(SERVICE + ".Filesystem").value("MountPoints"));
        if (!mounts.isEmpty()) d.mounted << it.key().path();
        d.parts << QJsonObject{{"device", name},
                               {"kind", block.value("IdType").toString()},
                               {"label", block.value("IdLabel").toString()},
                               {"size", block.value("Size").toLongLong()},
                               {"mountPoint", mounts.isEmpty() ? QString() : path(mounts.first())}};
    }
    std::stable_sort(all.begin(), all.end(), [](const Drive &a, const Drive &b) { return a.system < b.system; });
    return all;
}

void open(const Drive &drive, QObject *context, const std::function<void(int, const QString &)> &then) {
    if (!drive.mounted.isEmpty()) {
        Drive rest = drive;
        QDBusMessage unmount = call(rest.mounted.takeFirst(), "Filesystem", "Unmount");
        unmount << QVariantMap();
        auto *w =
            new QDBusPendingCallWatcher(QDBusConnection::systemBus().asyncCall(unmount, PASSWORD_WAIT_MS), context);
        QObject::connect(w, &QDBusPendingCallWatcher::finished, context, [=] {
            w->deleteLater();
            if (w->isError()) return then(-1, plainWords(w->error()));
            open(rest, context, then);
        });
        return;
    }
    QDBusMessage ask = call(drive.object, "Block", "OpenDevice");
    // O_EXCL: refused while any part of the drive is mounted, and nothing can mount it while it is open here.
    ask << QStringLiteral("r") << QVariantMap{{"flags", int(O_EXCL | O_CLOEXEC)}};
    auto *w = new QDBusPendingCallWatcher(QDBusConnection::systemBus().asyncCall(ask, PASSWORD_WAIT_MS), context);
    QObject::connect(w, &QDBusPendingCallWatcher::finished, context, [=] {
        w->deleteLater();
        if (w->isError()) {
            QString why = plainWords(w->error());
            if (why.contains("busy", Qt::CaseInsensitive))
                why = "The drive is in use: something on it is mounted or unlocked. Close it and try again.";
            return then(-1, why);
        }
        const auto handle = qdbus_cast<QDBusUnixFileDescriptor>(w->reply().arguments().value(0));
        const int fd = handle.isValid() ? fcntl(handle.fileDescriptor(), F_DUPFD_CLOEXEC, 3) : -1;
        // Never trust that "r" was honoured: everything after this relies on it.
        if (fd >= 0 && (fcntl(fd, F_GETFL) & O_ACCMODE) != O_RDONLY) {
            ::close(fd);
            return then(-1, "The system opened the drive for writing, so CoolPilot closed it again.");
        }
        then(fd, fd < 0 ? QStringLiteral("The system gave no access to the drive.") : QString());
    });
}

} // namespace drives
