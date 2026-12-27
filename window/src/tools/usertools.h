// What CoolPilot did for the user's own programs while the service ran as root, now done by the window itself, as the user (phase 3b of
// docs/native-rewrite-plan.md): Set up Vibe, Omo Agent, and Wipe files. Same URLs and answers as backend/coolpilot/routes/{vibe_app,omo_agent,wipe_files}.py.
// The window answers these paths in-process; coolpilot-tools (window/tools/) serves them on a socket so the contract tests can ask them like the service.
#pragma once

#include <QJsonObject>
#include <QJsonValue>
#include <QString>
#include <QProcessEnvironment>
#include <QStringList>
#include <functional>

namespace usertools {

struct Reply {
    int status = 200;
    QJsonValue body;
};
using Done = std::function<void(const Reply &)>;

inline Reply ok(const QJsonValue &body) { return {200, body}; }
inline Reply fail(const QString &message, int status = 400) { return {status, QJsonObject{{QStringLiteral("error"), message}}}; }

// The user's home; COOLPILOT_VIBE_HOME replaces it for every path of Vibe and Omo Agent (tests)
QString home();
// Is this a path of ours ("/vibe/...", "/omega-agent/...", "/wipe-files/...", without the "/api")? Then done is called, now or later.
bool handle(const QString &method, const QString &pathAndQuery, const QJsonValue &body, const Done &done);

// A program started in the user's session and left to itself: its own session, no input, output thrown away. `finished` (optional) hears how it ended.
bool launch(const QString &program, const QStringList &args, const std::function<void(int code, bool crashed)> &finished = {});
// Does the user's session have a display to open a window or a terminal on?
bool hasSession();
// A program by name on the user's usual places (~/.local/bin, /usr/local/bin, /usr/bin, /bin), else an empty string
QString which(const QString &name);
// Python's shlex.quote
QString shellQuote(const QString &s);
// Python's os.path.realpath for a path that may not exist: the existing part resolved, the rest as written
QString realPath(const QString &path);
// The window's environment with the usual PATH, for the programs of the user's own tools (Python's target_user.as_user)
QProcessEnvironment toolEnvironment();
// A program of the system (/usr/local/bin, /usr/bin, /bin), by its full path
QString systemTool(const QString &name);
// The first line `program args` prints, asked again only when `dependsOn` changes (the page polls); `then` gets "" when it fails or the file is missing
void answer(const QString &key, const QString &dependsOn, const QString &program, const QStringList &args, const std::function<void(const QString &)> &then);
// Python's str.splitlines for the text of a file
QStringList splitLines(const QString &text);
QStringList readLines(const QString &path);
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
bool handle(const QString &method, const QStringList &seg, const QString &query, const QJsonValue &body, const Done &done);
}

}  // namespace usertools
