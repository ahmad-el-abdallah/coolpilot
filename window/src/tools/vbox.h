// VirtualBox's own command, VBoxManage, run as the user: what the Virtual machines page (vms.cpp, vmcreate.cpp) stands
// on.
#pragma once

#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>
#include <functional>

namespace usertools::vms {

struct Result {
    int code = -1; // -1: it could not be started, crashed or took too long
    QString out, err;
    bool ok() const { return code == 0; }
    // The sentence VBoxManage gave for a failure, without its "VBoxManage: error:"
    QString error() const;
};
using Then = std::function<void(const Result &)>;

// "" when VirtualBox isn't installed. COOLPILOT_VBOXMANAGE names another one (tests)
QString program();
// Runs `VBoxManage args`; `then` is always called, later
void run(const QStringList &args, const Then &then, int timeoutMs = 60000);
// Runs any program the same way
void runProgram(const QString &program, const QStringList &args, const Then &then, int timeoutMs);

// One command after the other; stops at the first that fails and gives its sentence, or "" when all went well
void runAll(QList<QStringList> commands, const std::function<void(const QString &error)> &then);

// The answer of `showvminfo --machinereadable` and the like
QHash<QString, QString> machineReadable(const QString &text);
// The process that shows this machine's window, 0 when there is none
qint64 windowOf(const QString &uuid);

// The folders the page reads from and saves in; COOLPILOT_VM_HOME replaces the user's home (tests)
QString downloads();

// ---- vmcreate.cpp: the one long job (a download, or making a machine)

// {state: idle|running|ok|failed, step, percent, name, error}
QJsonObject job();
bool jobRunning();
void stopJob();
// Checks `body` and starts making the machine; throws Refusal
void create(const QJsonObject &body, int hostCpus, int hostMemoryMb);

// Checks shared by making a machine and changing one; they throw Refusal
int number(const QJsonObject &body, const QString &key, int from, int to, const QString &called);
QString choice(const QJsonObject &body, const QString &key, const QStringList &allowed, const QString &called);
QString machineName(const QJsonValue &value);

const QStringList FRONTENDS{QStringLiteral("separate"), QStringLiteral("gui"), QStringLiteral("headless")};
const QStringList AUDIO{QStringLiteral("pulse"), QStringLiteral("alsa"), QStringLiteral("default"),
                        QStringLiteral("null")};
const QStringList NETWORKS{QStringLiteral("nat"), QStringLiteral("bridged"), QStringLiteral("none")};

} // namespace usertools::vms
