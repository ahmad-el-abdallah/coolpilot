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
           "       coolpilot-wipe find <image-or-drive> [--json]\n"
           "                                          list deleted files that may still be there (needs sleuthkit), read-only\n"
           "       coolpilot-wipe worker              the helper CoolPilot starts: JSON lines on stdin and stdout\n"
           "       coolpilot-wipe --help | --version\n"
           "\n"
           "check exits 0 when everything can be wiped, and 1 when something is blocked.\n"
           "Nothing is wiped from the command line; wiping goes through the CoolPilot page, which asks first.\n";
}

bool isCommand(const QByteArray &argument) {
    return argument == "check" || argument == "worker" || argument == "find";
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

namespace {

int runFind(const QByteArrayList &arguments) {
    bool json = false;
    QByteArray image;
    for (const QByteArray &argument : arguments.mid(1)) {
        if (argument == "--json")
            json = true;
        else if (argument.startsWith("--") || !image.isEmpty()) {
            fprintf(stderr, "find takes one disk image or drive.\n%s", usage());
            return 1;
        } else
            image = argument;
    }
    if (image.isEmpty()) {
        fprintf(stderr, "find needs a disk image or drive.\n%s", usage());
        return 1;
    }
    const DeletedScanResult result = scanDeleted(image);
    if (json) {
        printf("%s", QJsonDocument(toJson(result)).toJson().constData());
        return result.error.isEmpty() ? 0 : 1;
    }
    if (!result.error.isEmpty()) {
        fprintf(stderr, "%s\n", qPrintable(result.error));
        return 1;
    }
    for (const DeletedFile &file : result.files)
        printf("%-12s %12lld  %s\n", qPrintable(DeletedFile::stateId(file.state)), static_cast<long long>(file.size), qPrintable(file.name));
    printf("%lld deleted files: %lld may still be there, %lld partly overwritten, %lld wiped by CoolPilot, %lld unreadable\n",
           static_cast<long long>(result.total), static_cast<long long>(result.recoverable), static_cast<long long>(result.partly),
           static_cast<long long>(result.wiped), static_cast<long long>(result.unreadable));
    return 0;
}

} // namespace

int runCommand(const QByteArrayList &arguments) {
    if (arguments.value(0) == "find")
        return runFind(arguments);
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
