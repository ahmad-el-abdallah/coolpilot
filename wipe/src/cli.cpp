#include "cli.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QLocale>

#include <cstdio>

namespace {

QString mediaId(Media media) {
    switch (media) {
    case Media::Hdd: return "hdd";
    case Media::Ssd: return "ssd";
    case Media::Flash: return "flash";
    case Media::Memory: return "memory";
    case Media::Unknown: break;
    }
    return "unknown";
}

QString typeId(Node::Type type) {
    switch (type) {
    case Node::Type::File: return "file";
    case Node::Type::Folder: return "folder";
    case Node::Type::Link: return "link";
    case Node::Type::Special: break;
    }
    return "special";
}

} // namespace

const char *usage() {
    return "Usage: coolpilot-wipe check <paths> [--json]\n"
           "                                          say what a wipe could promise, changing nothing\n"
           "       coolpilot-wipe worker              the helper CoolPilot starts: JSON lines on stdin and stdout\n"
           "       coolpilot-wipe --help | --version\n"
           "\n"
           "check exits 0 when everything can be wiped, and 1 when something is blocked.\n"
           "Nothing is wiped from the command line; wiping goes through the CoolPilot page, which asks first.\n";
}

bool isCommand(const QByteArray &argument) {
    return argument == "check" || argument == "worker";
}

QJsonObject toJson(const ScanItem &item) {
    QJsonObject object{{"path", QString::fromUtf8(item.path)},
                       {"verdict", Texts::levelId(item.verdict.level)},
                       {"reason", Texts::reasonId(item.verdict.reason)},
                       {"detail", Texts::reason(item.verdict.reason)}};
    if (!item.drive.mountPoint.isEmpty())
        object["drive"] = QJsonObject{{"mountPoint", QString::fromUtf8(item.drive.mountPoint)},
                                      {"filesystem", item.drive.fsType},
                                      {"media", mediaId(item.drive.media)},
                                      {"encrypted", item.drive.encrypted},
                                      {"trim", item.drive.canTrim}};
    if (item.blocked())
        return object;
    QJsonArray skipped;
    for (const auto &[path, reason] : item.skippedPaths)
        skipped << QJsonObject{{"path", QString::fromUtf8(path)}, {"reason", Texts::reasonId(reason)}};
    object["type"] = typeId(item.root.type);
    object["bytes"] = item.bytes;
    object["files"] = item.files;
    object["folders"] = item.folders;
    object["hidden"] = item.hidden;
    object["links"] = item.links;
    object["readOnly"] = item.readOnly;
    object["otherNames"] = item.namesElsewhere;
    object["openIn"] = QJsonArray::fromStringList(item.openIn);
    object["keptCount"] = item.skipped;
    object["kept"] = skipped;
    return object;
}

int runCommand(const QByteArrayList &arguments) {
    bool json = false, onlyPaths = false;
    QByteArrayList paths;
    for (const QByteArray &argument : arguments.mid(1)) {
        if (!onlyPaths && argument == "--") {
            onlyPaths = true;
        } else if (!onlyPaths && argument == "--json") {
            json = true;
        } else if (!onlyPaths && argument.startsWith("--")) {
            fprintf(stderr, "Unknown option %s\n%s", argument.constData(), usage());
            return 1;
        } else {
            paths << argument;
        }
    }
    if (paths.isEmpty()) {
        fprintf(stderr, "check needs at least one path.\n%s", usage());
        return 1;
    }

    const Scanner scanner;
    QJsonArray items;
    int blocked = 0;
    for (const QByteArray &path : std::as_const(paths)) {
        const ScanItem item = scanner.scan(path);
        blocked += item.blocked();
        if (json) {
            items << toJson(item);
            continue;
        }
        printf("%-8s %s\n", qPrintable(Texts::level(item.verdict.level)), item.path.constData());
        if (!item.blocked())
            printf("         %lld files, %lld hidden, %s%s\n", static_cast<long long>(item.files),
                   static_cast<long long>(item.hidden), qPrintable(QLocale::c().formattedDataSize(item.bytes)),
                   item.drive.encrypted ? ", on an encrypted drive" : "");
        printf("         %s\n", qPrintable(Texts::reason(item.verdict.reason)));
        for (const auto &[kept, reason] : item.skippedPaths)
            printf("         kept: %s (%s)\n", kept.constData(), qPrintable(Texts::reasonId(reason)));
    }
    if (json)
        printf("%s", QJsonDocument(QJsonObject{{"items", items}, {"blocked", blocked}}).toJson().constData());
    return blocked ? 1 : 0;
}
