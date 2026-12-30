// What CoolPilot does for the user's own programs, done by the window itself, as the user (the root service doesn't
// serve them): Set up Vibe, Omo Agent, Wipe & recover, and Virtual machines. tests/contract/test_vibe_app.py,
// test_omo_agent.py, test_wipe_files.py, test_recover.py and test_vms.py are the spec. The window answers these paths
// in-process; coolpilot-tools (window/tools/) serves them on a socket so the contract tests can ask them like the
// service.
#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>
#include <functional>

namespace usertools {

struct Reply {
    int status = 200;
    QJsonValue body;
};
// A refusal in words for the page; the routes answer it with a 400
struct Refusal {
    QString message;
};
using Done = std::function<void(const Reply &)>;

inline Reply ok(const QJsonValue &body) { return {200, body}; }
inline Reply fail(const QString &message, int status = 400) {
    return {status, QJsonObject{{QStringLiteral("error"), message}}};
}

// The user's home; COOLPILOT_VIBE_HOME replaces it for every path of Vibe (tests); Omo Agent has its own,
// COOLPILOT_OMEGA_HOME
QString home();
// Is this a path of ours ("/vibe/...", "/omega-agent/...", "/wipe-files/...", "/recover/...", "/vms/...", without the
// "/api")? Then done is called, now or later.
bool handle(const QString &method, const QString &pathAndQuery, const QJsonValue &body, const Done &done);

// A program started in the user's session and left to itself: its own session, no input, output thrown away. `finished`
// (optional) hears how it ended.
bool launch(const QString &program, const QStringList &args,
            const std::function<void(int code, bool crashed)> &finished = {});
// Opens one of the user's apps; throws Refusal. `name` is what the words call it.
void openApp(const QString &name, const QString &program);
// Does the user's session have a display to open a window or a terminal on?
bool hasSession();
// A program by name on the user's usual places (~/.local/bin, /usr/local/bin, /usr/bin, /bin), else an empty string
QString which(const QString &name);
// One word for a shell command: quoted if it has to be, as Python's shlex.quote does
QString shellQuote(const QString &s);
// The path without links, also when it doesn't exist: the existing part resolved, the rest as written
QString realPath(const QString &path);
// The window's environment with the usual PATH, for the programs of the user's own tools
QProcessEnvironment toolEnvironment();
// A program of the system (/usr/local/bin, /usr/bin, /bin), by its full path
QString systemTool(const QString &name);
// The first line `program args` prints, asked again only when `dependsOn` changes (the page polls); `then` gets "" when
// it fails or the file is missing
void answer(const QString &key, const QString &dependsOn, const QString &program, const QStringList &args,
            const std::function<void(const QString &)> &then);
// The lines of a file, split where Python's str.splitlines does
QStringList splitLines(const QString &text);
QStringList readLines(const QString &path);
QJsonArray lastLines(const QStringList &lines, int count);
// Writes a file (and the folders above it) in the user's home
bool writeText(const QString &path, const QString &text);

namespace vibe {
bool handle(const QString &method, const QStringList &seg, const QJsonValue &body, const Done &done);
}
namespace omo {
bool handle(const QString &method, const QStringList &seg, const QJsonValue &body, const Done &done);
}
namespace wipe {
// Is a wipe running right now? (Closing the window then asks first.)
bool busy();
bool handle(const QString &method, const QStringList &seg, const QString &query, const QJsonValue &body,
            const Done &done);
} // namespace wipe
namespace recover {
// Is a drive being copied, scanned or restored from right now? (Closing the window then asks first.)
bool busy();
bool handle(const QString &method, const QStringList &seg, const QString &query, const QJsonValue &body,
            const Done &done);
} // namespace recover
namespace vms {
// Is a virtual machine being made right now? (Closing the window then asks first.)
bool busy();
bool handle(const QString &method, const QStringList &seg, const QJsonValue &body, const Done &done);
} // namespace vms

} // namespace usertools
