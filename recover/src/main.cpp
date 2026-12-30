// coolpilot-recover: finds deleted files on a drive and copies them to another one. It never writes to the drive it
// reads, and it runs as the desktop user, never as root: the system asks for the password when a drive is opened.
#include "fsscan.h"
#include "worker.h"

#include <QCoreApplication>

#include <csignal>
#include <cstdio>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <unistd.h>

namespace {

// Damaged records can send a parser astray: it may use this much memory, and it ends with the helper.
void limitParser() {
    prctl(PR_SET_PDEATHSIG, SIGKILL);
#if !defined(__SANITIZE_ADDRESS__) // which reserves far more than it uses
    const rlimit memory{4ull << 30, 4ull << 30};
    setrlimit(RLIMIT_AS, &memory);
#endif
    const rlimit noCore{0, 0};
    setrlimit(RLIMIT_CORE, &noCore);
}

} // namespace

int main(int argc, char *argv[]) {
    const QByteArray first = argc > 1 ? argv[1] : "";
    if (first == "--version") {
        printf("coolpilot-recover " APP_VERSION "\n");
        return 0;
    }
    if (geteuid() == 0) {
        fprintf(stderr, "coolpilot-recover never runs as root. CoolPilot starts it as the desktop user.\n");
        return 1;
    }
    if (first == "scan" && argc == 3) {
        limitParser();
        return runScan(argv[2]);
    }
    if (first == "cat" && argc == 5) {
        limitParser();
        return runCat(argv[2], atoll(argv[3]), strtoull(argv[4], nullptr, 10));
    }
    QCoreApplication app(argc, argv);
    if (first == "worker") return runWorker();
    fprintf(stderr, "coolpilot-recover is the helper of CoolPilot's Recover page: open that page to use it.\n");
    return 1;
}
