// Scans and wipes the paths it is given, without asking. Only tests/disk-proof
// runs it, on disk images inside a throwaway virtual machine. As a guard
// against running it by hand on something real, it refuses any path that isn't
// inside the machine's own /proof folder.

#include "cli.h"
#include "deletedscan.h"
#include "freespace.h"
#include "wiper.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>

#include <cstdio>
#include <cstring>

int main(int argc, char *argv[]) {
    QCoreApplication app(argc, argv);
    WipeOptions options;
    QVector<ScanItem> items;
    const Scanner scanner("/nobody");
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--free-space") && i + 1 < argc) {
            if (!Scanner::itemPath(argv[i + 1]).startsWith("/proof/")) {
                fprintf(stderr, "%s is outside /proof\n", argv[i + 1]);
                return 2;
            }
            FreeSpaceOptions space;
            space.folder = argv[i + 1];
            const FreeSpaceResult result = FreeSpaceWiper(space).run();
            printf("free space: end %d, %lld bytes written, %lld kept by the system, %lld that no write could reach, "
                   "%s%s\n",
                   int(result.end), static_cast<long long>(result.written), static_cast<long long>(result.keptBySystem),
                   static_cast<long long>(result.unwritable), result.cleaned ? "cleaned up" : "NOT CLEANED UP",
                   result.error ? strerror(result.error) : "");
            return result.end == FreeSpaceResult::End::Full && result.cleaned ? 0 : 1;
        }
        if (!strcmp(argv[i], "--find") && i + 1 < argc) {
            // Read-only: fls and icat only read, so any disk image will do. One "state|size|name" per file.
            const DeletedScanResult result = scanDeleted(argv[i + 1]);
            if (!result.error.isEmpty()) {
                fprintf(stderr, "%s\n", qPrintable(result.error));
                return 1;
            }
            for (const DeletedFile &file : result.files)
                printf("%s|%lld|%s\n", qPrintable(DeletedFile::stateId(file.state)), static_cast<long long>(file.size),
                       qPrintable(file.name));
            return 0;
        }
        if (!strcmp(argv[i], "--read-only")) {
            options.clearReadOnly = true;
            continue;
        }
        if (!Scanner::itemPath(argv[i]).startsWith("/proof/")) {
            fprintf(stderr, "%s is outside /proof\n", argv[i]);
            return 2;
        }
        items << scanner.scan(argv[i]);
        printf("%s", QJsonDocument(toJson(items.last())).toJson(QJsonDocument::Compact).constData());
        printf("\n");
    }
    bool complete = !items.isEmpty();
    for (const ItemResult &result : Wiper(options).run(items)) {
        printf("%s: %s\n", result.path.constData(),
               result.complete ? qPrintable(Texts::levelId(result.level)) : "NOT COMPLETE");
        for (const Problem &problem : result.problems)
            printf("  %s: state %d, %s %s\n", problem.path.constData(), int(problem.state),
                   qPrintable(Texts::reasonId(problem.reason)), problem.error ? strerror(problem.error) : "");
        complete &= result.complete;
    }
    return complete ? 0 : 1;
}
