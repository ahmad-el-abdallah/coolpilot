// Makes a virtual machine: finds or downloads its installer, checks it, sets the machine up and starts it. The settings
// are the ones that were found to work: the window in a process of its own (see docs/pages.md), sound through
// PulseAudio or PipeWire, UEFI, and an SATA disk that grows as it fills.
#include "usertools.h"
#include "vbox.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QRegularExpression>
#include <QTemporaryDir>

#include <cmath>
#include <memory>

namespace usertools::vms {
namespace {

using Next = std::function<void()>;
using Found = std::function<void(const QString &path)>;

struct Job {
    QString state = QStringLiteral("idle"), step, name, error;
    int percent = -1;
    bool stop = false;
    QString uuid; // set once the machine exists, so a failure removes it again
    QPointer<QNetworkReply> reply;
};
Job g_job;

struct Plan {
    QString preset, name, iso, user, password, network, audio, frontend, adapter;
    int memory = 0, cpus = 0, disk = 0, vram = 0;
    bool start = true;
    QString osType = QStringLiteral("Debian_64"), additions, folder;
    int image = 1;
    bool pro = false;
    std::shared_ptr<QTemporaryDir> scratch; // the password and the script, gone when the job ends
};
using PlanPtr = std::shared_ptr<Plan>;

QString setting(const char *variable, const QString &usual) {
    const QString given = qEnvironmentVariable(variable);
    return given.isEmpty() ? usual : given;
}

void end(const QString &error) {
    const QString uuid = g_job.uuid;
    g_job.uuid.clear();
    g_job.percent = -1;
    g_job.step.clear();
    if (error.isEmpty()) {
        g_job.state = QStringLiteral("ok");
        return;
    }
    g_job.error = error;
    if (uuid.isEmpty()) {
        g_job.state = QStringLiteral("failed");
        return;
    }
    // Only ever the machine this job made: half a machine would be in the way of trying again
    g_job.step = QStringLiteral("Removing the unfinished machine");
    run({QStringLiteral("unregistervm"), uuid, QStringLiteral("--delete")}, [](const Result &) {
        g_job.state = QStringLiteral("failed");
        g_job.step.clear();
    });
}

// Says what is being done; false when the user stopped the job (it has ended then)
bool step(const QString &words) {
    if (g_job.stop) {
        end(QStringLiteral("Stopped"));
        return false;
    }
    g_job.step = words;
    g_job.percent = -1;
    return true;
}

QNetworkAccessManager *network() {
    static auto *manager = new QNetworkAccessManager(QCoreApplication::instance());
    return manager;
}

void checkSum(const QString &path, const QString &sum, const std::function<void(bool)> &then) {
    runProgram(
        systemTool(QStringLiteral("sha256sum")), {QStringLiteral("-b"), QStringLiteral("--"), path},
        [sum, then](const Result &r) {
            // a name with a backslash in it makes sha256sum start the line with one
            then(r.ok() && r.out.contains(sum, Qt::CaseInsensitive));
        },
        30 * 60 * 1000);
}

// Downloads `url` as `target`, going on with a part that is there, and keeps it only if its checksum is right
void download(const QString &url, const QString &target, const QString &sum, const Found &then) {
    const QString part = target + QStringLiteral(".part");
    QDir().mkpath(QFileInfo(target).absolutePath());
    auto file = std::make_shared<QFile>(part);
    if (!file->open(QIODevice::ReadWrite | QIODevice::Append)) {
        end(QStringLiteral("can't write in %1").arg(QFileInfo(target).absolutePath()));
        return;
    }
    const qint64 had = file->size();
    QNetworkRequest request{QUrl(url)};
    if (had > 0) request.setRawHeader("Range", "bytes=" + QByteArray::number(had) + "-");
    request.setTransferTimeout(60000);
    QNetworkReply *reply = network()->get(request);
    reply->setReadBufferSize(8 << 20);
    g_job.reply = reply;
    auto fullDisk = std::make_shared<bool>(false);
    auto save = [reply, file, fullDisk, had] {
        // A server that doesn't go on from the middle sends everything again
        if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 200 &&
            file->property("fresh").isNull()) {
            file->resize(0);
            file->setProperty("fresh", true);
        }
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status != 200 && status != 206) return;
        const QByteArray bytes = reply->readAll();
        if (file->write(bytes) != bytes.size()) {
            *fullDisk = true;
            reply->abort();
            return;
        }
        const double length = reply->header(QNetworkRequest::ContentLengthHeader).toDouble();
        const double total = length + (status == 206 ? double(had) : 0);
        if (length > 0) g_job.percent = int(double(file->size()) * 100 / total);
    };
    QObject::connect(reply, &QNetworkReply::readyRead, reply, save);
    QObject::connect(reply, &QNetworkReply::finished, reply, [=] {
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (reply->error() == QNetworkReply::NoError) save();
        reply->deleteLater();
        const bool written = file->flush() && !*fullDisk;
        file->close();
        if (g_job.stop) return end(QStringLiteral("Stopped. The download goes on from here next time."));
        if (!written) return end(QStringLiteral("could not save the download: is the disk full?"));
        // 416: the whole file was there already
        if (reply->error() != QNetworkReply::NoError && status != 416)
            return end(
                QStringLiteral("the download failed: %1. Try again, it goes on from here.").arg(reply->errorString()));
        if (!step(QStringLiteral("Checking the download"))) return;
        checkSum(part, sum, [=](bool good) {
            if (!good) {
                QFile::remove(part);
                return end(
                    QStringLiteral("the download is damaged (its checksum is wrong) and was deleted. Try again."));
            }
            QFile::remove(target);
            if (!QFile::rename(part, target)) return end(QStringLiteral("could not save %1").arg(target));
            then(target);
        });
    });
}

// Reads the publisher's list of checksums at `base`/SHA256SUMS, picks the file that matches `name`, and gets it
void fetch(const QString &base, const QRegularExpression &name, const QString &what, const Found &then) {
    if (!step(QStringLiteral("Looking for %1").arg(what))) return;
    QNetworkRequest request{QUrl(base + QStringLiteral("/SHA256SUMS"))};
    request.setTransferTimeout(30000);
    QNetworkReply *reply = network()->get(request);
    g_job.reply = reply;
    QObject::connect(reply, &QNetworkReply::finished, reply, [=] {
        reply->deleteLater();
        if (g_job.stop) return end(QStringLiteral("Stopped"));
        if (reply->error() != QNetworkReply::NoError)
            return end(QStringLiteral("could not reach the download page of %1: %2").arg(what, reply->errorString()));
        static const QRegularExpression entry(QStringLiteral("^([0-9a-fA-F]{64})\\s+\\*?(\\S+)\\s*$"));
        for (const QString &line : splitLines(QString::fromUtf8(reply->readAll()))) {
            const auto m = entry.match(line);
            if (!m.hasMatch() || !name.match(m.captured(2)).hasMatch()) continue;
            const QString sum = m.captured(1), file = m.captured(2), target = downloads() + QLatin1Char('/') + file;
            auto get = [=] {
                if (step(QStringLiteral("Downloading %1").arg(file)))
                    download(base + QLatin1Char('/') + file, target, sum, then);
            };
            if (!QFileInfo::exists(target)) return get();
            if (!step(QStringLiteral("Checking %1").arg(file))) return;
            checkSum(target, sum, [=](bool good) {
                if (good) return then(target);
                end(QStringLiteral("%1 is there but damaged or from somewhere else. Delete it and try again.")
                        .arg(target));
            });
            return;
        }
        end(QStringLiteral("no download of %1 was found").arg(what));
    });
}

// ---- Windows

// Guest Additions: from the distribution's package, the Downloads folder, or VirtualBox's own site
void withAdditions(const Found &then) {
    run({QStringLiteral("--version")}, [then](const Result &r) {
        static const QRegularExpression number(QStringLiteral("(\\d+\\.\\d+\\.\\d+)"));
        const auto lines = splitLines(r.out.trimmed()); // a warning about the kernel module may come first
        const QString version = number.match(lines.isEmpty() ? QString() : lines.last()).captured(1);
        if (version.isEmpty()) return end(QStringLiteral("could not read VirtualBox's version"));
        const QString file = QStringLiteral("VBoxGuestAdditions_%1.iso").arg(version);
        if (qEnvironmentVariableIsEmpty("COOLPILOT_VBOXMANAGE"))
            for (const QString &path : {QStringLiteral("/usr/lib/virtualbox/additions/VBoxGuestAdditions.iso"),
                                        QStringLiteral("/usr/share/virtualbox/VBoxGuestAdditions.iso"),
                                        QStringLiteral("/opt/VirtualBox/additions/VBoxGuestAdditions.iso")})
                if (QFileInfo(path).isFile()) return then(path);
        const QString base =
            setting("COOLPILOT_VM_ADDITIONS_URL", QStringLiteral("https://download.virtualbox.org/virtualbox"));
        fetch(base + QLatin1Char('/') + version,
              QRegularExpression(QLatin1Char('^') + QRegularExpression::escape(file) + QLatin1Char('$')),
              QStringLiteral("the VirtualBox drivers for Windows"), then);
    });
}

// VirtualBox's script for the end of a Windows installation, with signing in by itself made to last. "" when VirtualBox
// has it somewhere unknown: its own one signs in at least the first time.
QString finishingScript(const Plan &plan) {
    QString text;
    for (const QString &folder :
         {setting("COOLPILOT_VBOX_TEMPLATES", QStringLiteral("/usr/share/virtualbox/UnattendedTemplates")),
          QStringLiteral("/usr/lib/virtualbox/UnattendedTemplates"),
          QStringLiteral("/opt/VirtualBox/UnattendedTemplates")}) {
        QFile f(folder + QStringLiteral("/win_postinstall.cmd"));
        if (!f.open(QIODevice::ReadOnly)) continue;
        text = QString::fromUtf8(f.readAll());
        break;
    }
    const QString mark = QStringLiteral("@@VBOX_COND_HAS_POST_INSTALL_COMMAND@@");
    if (text.count(mark) != 1) return {};
    const QString key = QStringLiteral("\"HKLM\\SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Winlogon\"");
    const QString ours =
        QStringLiteral(
            "rem CoolPilot: sign in by itself on every start, a password that doesn't run out, no sleep.\n"
            "reg.exe ADD %1 /v AutoAdminLogon /t REG_SZ /d 1 /f > nul 2>&1\n"
            "reg.exe ADD %1 /v DefaultUserName /t REG_SZ /d \"@@VBOX_INSERT_USER_LOGIN@@\" /f > nul 2>&1\n"
            "reg.exe ADD %1 /v DefaultPassword /t REG_SZ /d \"@@VBOX_INSERT_USER_PASSWORD@@\" /f > nul 2>&1\n"
            "reg.exe DELETE %1 /v AutoLogonCount /f > nul 2>&1\n"
            "net accounts /maxpwage:unlimited > nul 2>&1\n"
            "powercfg /hibernate off\n"
            "rem The power button shuts down, so that VirtualBox can ask for it.\n"
            "powercfg /setacvalueindex SCHEME_CURRENT SUB_BUTTONS PBUTTONACTION 3\n"
            "powercfg /setdcvalueindex SCHEME_CURRENT SUB_BUTTONS PBUTTONACTION 3\n"
            "powercfg /setactive SCHEME_CURRENT\n"
            "powercfg /change standby-timeout-ac 0\n"
            "powercfg /change standby-timeout-dc 0\n"
            "powercfg /change monitor-timeout-ac 0\n"
            "powercfg /change monitor-timeout-dc 0\n\n")
            .arg(key);
    const QString path = plan.scratch->filePath(QStringLiteral("finish.cmd"));
    return writeText(path, text.replace(mark, ours + mark)) ? path : QString();
}

QStringList unattended(const Plan &plan) {
    const QString secret = plan.scratch->filePath(QStringLiteral("secret"));
    QFile f(secret);
    if (!f.open(QIODevice::WriteOnly) || !f.setPermissions(QFile::ReadOwner | QFile::WriteOwner)) return {};
    f.write(plan.password.toUtf8());
    f.close();
    QString host = plan.name.toLower();
    static const QRegularExpression odd(QStringLiteral("[^a-z0-9]+"));
    host = host.replace(odd, QStringLiteral("-")).left(15);
    while (host.startsWith(QLatin1Char('-'))) host.remove(0, 1);
    while (host.endsWith(QLatin1Char('-'))) host.chop(1);
    if (host.isEmpty()) host = QStringLiteral("windows");
    QStringList args{QStringLiteral("unattended"),
                     QStringLiteral("install"),
                     g_job.uuid,
                     QStringLiteral("--iso=") + plan.iso,
                     QStringLiteral("--user=") + plan.user,
                     QStringLiteral("--full-user-name=") + plan.user,
                     QStringLiteral("--user-password-file=") + secret,
                     QStringLiteral("--admin-password-file=") + secret,
                     QStringLiteral("--install-additions"),
                     QStringLiteral("--additions-iso=") + plan.additions,
                     QStringLiteral("--image-index=%1").arg(plan.image),
                     QStringLiteral("--hostname=%1.local").arg(host)};
    // Microsoft's public key for installing Pro without a licence. It doesn't activate Windows, it only answers the
    // question setup would stop at.
    if (plan.pro) args << QStringLiteral("--key=VK7JG-NPHTM-C97JM-9MPGT-3V66T");
    const QString script = finishingScript(plan);
    if (!script.isEmpty()) args << QStringLiteral("--post-install-template=") + script;
    return args;
}

// ---- the machine

void build(const PlanPtr &plan) {
    if (!step(QStringLiteral("Creating the machine"))) return;
    const bool windows = plan->preset == QLatin1String("windows");
    run({QStringLiteral("createvm"), QStringLiteral("--name"), plan->name, QStringLiteral("--ostype"), plan->osType,
         QStringLiteral("--register")},
        [plan, windows](const Result &r) {
            if (!r.ok()) return end(r.error());
            static const QRegularExpression id(QStringLiteral("UUID: ([0-9a-f-]{36})"));
            static const QRegularExpression file(QStringLiteral("Settings file: '(.+)'"));
            g_job.uuid = id.match(r.out).captured(1);
            const QString config = file.match(r.out).captured(1);
            if (g_job.uuid.isEmpty() || config.isEmpty())
                return end(QStringLiteral("VirtualBox gave an answer CoolPilot doesn't know"));
            const QString vm = g_job.uuid, disk = QFileInfo(config).absolutePath() + QLatin1Char('/') + plan->name +
                                                  QStringLiteral(".vdi");
            const QString controller = QStringLiteral("SATA Controller");
            QStringList modify{
                QStringLiteral("modifyvm"), vm, QStringLiteral("--memory"), QString::number(plan->memory),
                QStringLiteral("--cpus"), QString::number(plan->cpus), QStringLiteral("--vram"),
                QString::number(plan->vram), QStringLiteral("--graphicscontroller"),
                windows ? QStringLiteral("vboxsvga") : QStringLiteral("vmsvga"), QStringLiteral("--firmware"),
                QStringLiteral("efi"), QStringLiteral("--ioapic"), QStringLiteral("on"),
                QStringLiteral("--rtc-use-utc"), QStringLiteral("on"),
                // the disk first: an installer left in the drive doesn't start again after the installation
                QStringLiteral("--boot1"), QStringLiteral("disk"), QStringLiteral("--boot2"), QStringLiteral("dvd"),
                QStringLiteral("--boot3"), QStringLiteral("none"), QStringLiteral("--boot4"), QStringLiteral("none"),
                QStringLiteral("--clipboard-mode"), QStringLiteral("bidirectional"), QStringLiteral("--drag-and-drop"),
                QStringLiteral("bidirectional"), QStringLiteral("--audio-driver"), plan->audio,
                QStringLiteral("--audio-enabled"), QStringLiteral("on"), QStringLiteral("--audio-out"),
                QStringLiteral("on"), QStringLiteral("--audio-in"), QStringLiteral("off"),
                QStringLiteral("--default-frontend"), plan->frontend, QStringLiteral("--usb-ehci"),
                QStringLiteral("on"), QStringLiteral("--nic-type1"), QStringLiteral("82540EM"),
                QStringLiteral("--nic1"), plan->network};
            if (plan->network == QLatin1String("bridged"))
                modify << QStringLiteral("--bridge-adapter1") << plan->adapter;
            if (windows)
                modify << QStringLiteral("--audio-controller") << QStringLiteral("hda")
                       << QStringLiteral("--paravirt-provider") << QStringLiteral("hyperv") << QStringLiteral("--mouse")
                       << QStringLiteral("usbtablet");
            if (plan->osType.startsWith(QLatin1String("Windows11")))
                modify << QStringLiteral("--tpm-type") << QStringLiteral("2.0");
            const auto attach = [&](int port, const QString &type, const QString &medium) {
                return QStringList{QStringLiteral("storageattach"), vm,
                                   QStringLiteral("--storagectl"),  controller,
                                   QStringLiteral("--port"),        QString::number(port),
                                   QStringLiteral("--device"),      QStringLiteral("0"),
                                   QStringLiteral("--type"),        type,
                                   QStringLiteral("--medium"),      medium};
            };
            const QList<QStringList> commands{
                modify,
                {QStringLiteral("createmedium"), QStringLiteral("disk"), QStringLiteral("--filename"), disk,
                 QStringLiteral("--size"), QString::number(plan->disk * 1024), QStringLiteral("--format"),
                 QStringLiteral("VDI")},
                {QStringLiteral("storagectl"), vm, QStringLiteral("--name"), controller, QStringLiteral("--add"),
                 QStringLiteral("sata"), QStringLiteral("--controller"), QStringLiteral("IntelAhci"),
                 QStringLiteral("--portcount"), QStringLiteral("4"), QStringLiteral("--hostiocache"),
                 QStringLiteral("off"), QStringLiteral("--bootable"), QStringLiteral("on")},
                attach(0, QStringLiteral("hdd"), disk) +
                    QStringList{QStringLiteral("--nonrotational"), QStringLiteral("on")},
                attach(1, QStringLiteral("dvddrive"), windows ? QStringLiteral("emptydrive") : plan->iso)};
            runAll(commands, [plan, windows, vm](const QString &error) {
                if (!error.isEmpty()) return end(error);
                const auto start = [plan, vm] {
                    if (!plan->start) return end({});
                    if (!step(QStringLiteral("Starting it"))) return;
                    run({QStringLiteral("startvm"), vm, QStringLiteral("--type"), plan->frontend}, [](const Result &r) {
                        g_job.uuid.clear(); // it is whole: a machine that doesn't start is kept, to change its settings
                        end(r.ok() ? QString()
                                   : QStringLiteral("The machine was made, but did not start: ") + r.error());
                    });
                };
                if (!windows) return start();
                if (!step(QStringLiteral("Preparing the installation"))) return;
                const QStringList install = unattended(*plan);
                if (install.isEmpty()) return end(QStringLiteral("could not write a temporary file"));
                run(install, [install, start](const Result &r) {
                    if (r.ok()) return start();
                    if (!r.err.contains(QLatin1String("password-file"))) return end(r.error());
                    // VirtualBox 7.0 has one password for both accounts, under an older name
                    QStringList older;
                    for (const QString &word : install)
                        if (!word.startsWith(QLatin1String("--admin-password-file")))
                            older << QString(word).replace(QLatin1String("--user-password-file"),
                                                           QLatin1String("--password-file"));
                    run(older, [start](const Result &again) {
                        if (!again.ok()) return end(again.error());
                        start();
                    });
                });
            });
        });
}

void readWindows(const PlanPtr &plan, const Next &then) {
    if (!step(QStringLiteral("Reading the Windows installer"))) return;
    run({QStringLiteral("unattended"), QStringLiteral("detect"), QStringLiteral("--iso=") + plan->iso,
         QStringLiteral("--machine-readable")},
        [plan, then](const Result &r) {
            if (!r.ok()) return end(r.error());
            const QHash<QString, QString> v = machineReadable(r.out);
            const QString type = v.value(QStringLiteral("OSTypeId"));
            if (!type.startsWith(QLatin1String("Windows")))
                return end(QStringLiteral("this file isn't a Windows installer"));
            if (v.value(QStringLiteral("IsInstallSupported")) != QLatin1String("on"))
                return end(QStringLiteral("VirtualBox can't install this version of Windows by itself"));
            plan->osType = type;
            static const QRegularExpression pro(QStringLiteral("^Windows 1[01] Pro \\("));
            for (int i = 1; v.contains(QStringLiteral("ImageIndex%1").arg(i)); ++i)
                if (pro.match(v.value(QStringLiteral("ImageIndex%1").arg(i))).hasMatch()) {
                    plan->image = i;
                    plan->pro = true;
                    break;
                }
            withAdditions([plan, then](const QString &path) {
                plan->additions = path;
                then();
            });
        });
}

} // namespace

QJsonObject job() {
    return {{"state", g_job.state},
            {"step", g_job.step},
            {"name", g_job.name},
            {"error", g_job.error},
            {"percent", g_job.percent < 0 ? QJsonValue(QJsonValue::Null) : QJsonValue(g_job.percent)}};
}

bool jobRunning() { return g_job.state == QLatin1String("running"); }

void stopJob() {
    if (!jobRunning()) return;
    g_job.stop = true;
    if (g_job.reply) g_job.reply->abort();
}

int number(const QJsonObject &body, const QString &key, int from, int to, const QString &called) {
    const QJsonValue v = body.value(key);
    if (!v.isDouble() || v.toDouble() != std::floor(v.toDouble()) || v.toDouble() < from || v.toDouble() > to)
        throw Refusal{QStringLiteral("%1 must be a whole number from %2 to %3").arg(called).arg(from).arg(to)};
    return v.toInt();
}

QString choice(const QJsonObject &body, const QString &key, const QStringList &allowed, const QString &called) {
    const QString v = body.value(key).toString();
    if (!allowed.contains(v))
        throw Refusal{QStringLiteral("%1 must be one of: %2").arg(called, allowed.join(QStringLiteral(", ")))};
    return v;
}

QString machineName(const QJsonValue &value) {
    // It becomes a folder and a file name
    static const QRegularExpression good(QStringLiteral("^[\\p{L}\\p{N}][\\p{L}\\p{N} ._()-]{0,59}$"),
                                         QRegularExpression::UseUnicodePropertiesOption);
    const QString name = value.toString().trimmed();
    if (!good.match(name).hasMatch() || name.contains(QLatin1String("..")))
        throw Refusal{QStringLiteral(
            "the name can have letters, numbers, spaces and . _ - ( ), and starts with a letter or number")};
    return name;
}

void create(const QJsonObject &body, int hostCpus, int hostMemoryMb) {
    if (jobRunning()) throw Refusal{QStringLiteral("a machine is being made already")};
    auto plan = std::make_shared<Plan>();
    plan->preset = choice(body, QStringLiteral("preset"),
                          {QStringLiteral("kali"), QStringLiteral("windows"), QStringLiteral("other")},
                          QStringLiteral("the system"));
    plan->name = machineName(body.value(QStringLiteral("name")));
    plan->memory = number(body, QStringLiteral("memory"), 512, hostMemoryMb, QStringLiteral("memory (MB)"));
    plan->cpus = number(body, QStringLiteral("cpus"), 1, hostCpus, QStringLiteral("processors"));
    plan->disk = number(body, QStringLiteral("disk_gb"), 8, 4096, QStringLiteral("the disk (GB)"));
    plan->vram = body.contains(QStringLiteral("vram"))
                     ? number(body, QStringLiteral("vram"), 16, 256, QStringLiteral("video memory (MB)"))
                     : 128;
    plan->audio = choice(body, QStringLiteral("audio"), AUDIO, QStringLiteral("sound"));
    plan->network = choice(body, QStringLiteral("network"), NETWORKS, QStringLiteral("network"));
    plan->frontend = choice(body, QStringLiteral("frontend"), FRONTENDS, QStringLiteral("the window"));
    plan->start = body.value(QStringLiteral("start")).toBool(true);
    plan->adapter = body.value(QStringLiteral("adapter")).toString();
    if (plan->network == QLatin1String("bridged") && plan->adapter.isEmpty())
        throw Refusal{QStringLiteral("there is no network card to bridge to: choose NAT")};
    plan->iso = body.value(QStringLiteral("iso")).toString();
    const bool windows = plan->preset == QLatin1String("windows");
    if (plan->iso.isEmpty() && plan->preset != QLatin1String("kali"))
        throw Refusal{QStringLiteral("choose an installer (an .iso file) first")};
    if (!plan->iso.isEmpty() &&
        (!plan->iso.startsWith(QLatin1Char('/')) || !plan->iso.endsWith(QLatin1String(".iso"), Qt::CaseInsensitive) ||
         !QFileInfo(plan->iso).isFile()))
        throw Refusal{QStringLiteral("there is no .iso file at %1").arg(plan->iso)};
    if (windows) {
        plan->user = body.value(QStringLiteral("user")).toString().trimmed();
        plan->password = body.value(QStringLiteral("password")).toString();
        static const QRegularExpression user(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9._-]{0,19}$"));
        if (!user.match(plan->user).hasMatch() || plan->user.endsWith(QLatin1Char('.')))
            throw Refusal{QStringLiteral("the user name can have up to 20 letters, numbers and . _ -")};
        // It is written into a Windows script, where these mean something
        static const QRegularExpression odd(QStringLiteral("[%\"^&|<>!\\x00-\\x1f]"));
        if (plan->password.isEmpty() || plan->password.size() > 100 || odd.match(plan->password).hasMatch())
            throw Refusal{QStringLiteral("choose a password without % \" ^ & | < > !")};
        if (plan->memory < 2048 || plan->disk < 32)
            throw Refusal{QStringLiteral("Windows needs at least 2048 MB of memory and a 32 GB disk")};
        plan->scratch = std::make_shared<QTemporaryDir>();
        if (!plan->scratch->isValid()) throw Refusal{QStringLiteral("could not make a temporary folder")};
    }
    g_job = Job{};
    g_job.state = QStringLiteral("running");
    g_job.name = plan->name;
    g_job.step = QStringLiteral("Checking the name");
    run({QStringLiteral("showvminfo"), plan->name, QStringLiteral("--machinereadable")},
        [plan, windows](const Result &r) {
            if (r.ok()) return end(QStringLiteral("there is a machine called %1 already").arg(plan->name));
            if (windows) return readWindows(plan, [plan] { build(plan); });
            if (!plan->iso.isEmpty()) return build(plan);
            fetch(setting("COOLPILOT_VM_KALI_URL", QStringLiteral("https://cdimage.kali.org/current")),
                  QRegularExpression(QStringLiteral("^kali-linux-[0-9][0-9.a-z]*-installer-amd64\\.iso$")),
                  QStringLiteral("Kali Linux"), [plan](const QString &path) {
                      plan->iso = path;
                      build(plan);
                  });
        });
}

} // namespace usertools::vms
