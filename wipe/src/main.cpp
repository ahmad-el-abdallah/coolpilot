// coolpilot-wipe: the helper behind CoolPilot's "Wipe files" page. It scans
// files, wipes them, and says how sure it is that they are gone. It runs as
// the desktop user, never as root.

#include <QCoreApplication>

#include <cstdio>
#include <sys/resource.h>
#include <unistd.h>

#include "cli.h"
#include "worker.h"

int main(int argc, char *argv[]) {
    // The arguments are kept as bytes: a file name doesn't have to be valid text.
    QByteArrayList arguments;
    for (int i = 1; i < argc; ++i)
        arguments << argv[i];
    const QByteArray first = arguments.value(0);
    if (first.isEmpty() || first == "--help" || first == "-h") {
        printf("%s", usage());
        return first.isEmpty() ? 1 : 0;
    }
    if (first == "--version" || first == "-v") {
        printf("coolpilot-wipe " APP_VERSION "\n");
        return 0;
    }
    if (geteuid() == 0) {
        fprintf(stderr, "coolpilot-wipe never runs as root. CoolPilot starts it as the desktop user.\n");
        return 1;
    }
    // Walking folders holds one file open for each level.
    rlimit files{};
    if (getrlimit(RLIMIT_NOFILE, &files) == 0 && files.rlim_cur < files.rlim_max) {
        files.rlim_cur = qMin<rlim_t>(files.rlim_max, 65536);
        setrlimit(RLIMIT_NOFILE, &files);
    }
    QCoreApplication app(argc, argv);
    if (first == "worker")
        return runWorker();
    if (isCommand(first))
        return runCommand(arguments);
    fprintf(stderr, "Unknown command %s\n%s", first.constData(), usage());
    return 1;
}
