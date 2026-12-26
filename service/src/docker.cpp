#include "docker.h"

#include "engine.h"
#include "pyformat.h"
#include "tools.h"

#include <QDate>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QDateTime>
#include <QRegularExpression>
#include <QTime>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QTimer>
#include <cmath>
#include <memory>

namespace docker {
namespace {

using api::Done;
using engine::Response;

void say(const Done &done, int status, const QJsonValue &body) { done(Reply{status, body}); }
void fail(const Done &done, const QString &message, int status = 400) { say(done, status, QJsonObject{{"error", message}}); }

double nowSeconds() { return static_cast<double>(QDateTime::currentMSecsSinceEpoch()) / 1000.0; }

// dict.get(key, fallback): the value when the key is there (even null), the fallback when it is not
QJsonValue get(const QJsonObject &o, const char *key, const QJsonValue &fallback = QJsonValue(QJsonValue::Null)) {
    const QString k = QLatin1String(key);
    return o.contains(k) ? o.value(k) : fallback;
}
QJsonObject obj(const QJsonValue &v) { return v.toObject(); }
// `value or fallback`
QJsonValue orElse(const QJsonValue &v, const QJsonValue &fallback) { return py::truthy(v) ? v : fallback; }

// "2026-12-20T10:11:12.123456789Z" -> "2026-12-20 10:11:12"
QString shortTime(const QJsonValue &v) { return v.toString().left(19).replace(QLatin1Char('T'), QLatin1Char(' ')); }

QString whatItIs(const Response &r) { return r.failure(); }

// What to tell the person when a call failed; `missing` names what was looked up
QString apiError(const Response &r, const QString &missing) {
    if (r.status == 404 || r.failure().contains(QLatin1String("404"))) return QStringLiteral("%1 not found").arg(missing);
    return QStringLiteral("Docker API error: %1").arg(r.failure());
}

QJsonArray parsePorts(const QJsonValue &portsValue) {
    QJsonArray out;
    const QJsonObject ports = portsValue.toObject();
    for (auto it = ports.begin(); it != ports.end(); ++it) {
        const QJsonValue bindings = it.value();
        if (py::truthy(bindings)) {
            for (const QJsonValue &bv : bindings.toArray()) {
                const QJsonObject b = bv.toObject();
                const QString ip = get(b, "HostIp", QString()).toString(), port = get(b, "HostPort", QString()).toString();
                if (!ip.isEmpty() && ip != QLatin1String("0.0.0.0")) out.append(QStringLiteral("%1:%2->%3").arg(ip, port, it.key()));
                else out.append(QStringLiteral("%1->%2").arg(port, it.key()));
            }
        } else {
            out.append(QStringLiteral("%1 (not published)").arg(it.key()));
        }
    }
    return out;
}

QJsonObject composeMeta(const QJsonValue &labelsValue) {
    const QJsonObject labels = labelsValue.toObject();
    return {{"project", get(labels, "com.docker.compose.project", QString())},
            {"service", get(labels, "com.docker.compose.service", QString())},
            {"working_dir", get(labels, "com.docker.compose.project.working_dir", QString())},
            {"oneoff", py::str(get(labels, "com.docker.compose.oneoff", QString())).toLower() == QLatin1String("true")}};
}

QString shortId(const QJsonObject &attrs) { return attrs["Id"].toString().left(12); }
QString containerName(const QJsonObject &attrs) { QString n = attrs["Name"].toString(); while (n.startsWith(QLatin1Char('/'))) n.remove(0, 1); return n; }
QString containerStatus(const QJsonObject &attrs) { return obj(attrs["State"])["Status"].toString(); }

// The containers the Engine lists, each looked at one by one (what the SDK does); `done(objects, error)`
void inspectAll(bool all, std::function<void(QList<QJsonObject>, QString)> done) {
    engine::get(QStringLiteral("/containers/json"), [done](const Response &list) {
        if (!list.ok()) return done({}, list.failure());
        std::vector<std::pair<QString, engine::Query>> gets;
        for (const QJsonValue &c : list.json().toArray()) gets.push_back({QStringLiteral("/containers/%1/json").arg(engine::quote(c.toObject()["Id"].toString())), {}});
        engine::all(gets, [done](std::vector<Response> answers) {
            QList<QJsonObject> out;
            for (const Response &r : answers) {
                if (!r.ok()) return done({}, r.failure());
                out.append(r.json().toObject());
            }
            done(out, QString());
        });
    }, {{QStringLiteral("all"), all ? QStringLiteral("1") : QStringLiteral("0")}});
}

void listContainers(bool all, Done done) {
    inspectAll(all, [done](QList<QJsonObject> found, QString err) {
        if (!err.isEmpty()) return fail(done, QStringLiteral("Failed to list containers: ") + err);
        QJsonArray rows;
        for (const QJsonObject &a : found) {
            const QJsonObject config = obj(a["Config"]), host = obj(a["HostConfig"]), state = obj(a["State"]);
            QJsonObject row{{"id", shortId(a)}, {"name", containerName(a)}, {"image", get(config, "Image", QString())}, {"status", containerStatus(a)},
                            {"state", get(state, "Status", QString())}, {"ports", parsePorts(get(obj(a["NetworkSettings"]), "Ports", QJsonObject()))},
                            {"created", shortTime(get(a, "Created", QString()))},
                            {"restart_policy", get(obj(host["RestartPolicy"]), "Name", QStringLiteral("no"))},
                            {"labels", orElse(get(config, "Labels", QJsonObject()), QJsonObject())}};
            const QJsonObject meta = composeMeta(config["Labels"]);
            for (auto it = meta.begin(); it != meta.end(); ++it) row.insert(it.key(), it.value());
            rows.append(row);
        }
        say(done, 200, rows);
    });
}

// One container as the SDK's containers.get() gives it, or the words for why not
void oneContainer(const QString &ref, std::function<void(QJsonObject, QString)> done) {
    engine::get(QStringLiteral("/containers/%1/json").arg(engine::quote(ref)), [done, ref](const Response &r) {
        if (!r.ok()) return done({}, apiError(r, QStringLiteral("Container %1").arg(ref)));
        done(r.json().toObject(), QString());
    });
}

void inspectContainer(const QString &ref, Done done) {
    oneContainer(ref, [done](QJsonObject a, QString err) { err.isEmpty() ? say(done, 200, a) : fail(done, err); });
}

void containerDetails(const QString &ref, Done done) {
    oneContainer(ref, [done](QJsonObject a, QString err) {
        if (!err.isEmpty()) return fail(done, err);
        const QJsonObject state = obj(a["State"]), config = obj(a["Config"]), host = obj(a["HostConfig"]), net = obj(a["NetworkSettings"]);
        const QJsonObject health = obj(get(state, "Health", QJsonObject()));
        QJsonObject networks;
        const QJsonObject nets = obj(get(net, "Networks", QJsonObject()));
        for (auto it = nets.begin(); it != nets.end(); ++it) {
            const QJsonObject n = it.value().toObject();
            networks[it.key()] = QJsonObject{{"ip", get(n, "IPAddress", QString())}, {"gateway", get(n, "Gateway", QString())}, {"mac", get(n, "MacAddress", QString())}};
        }
        QJsonArray mounts;
        for (const QJsonValue &mv : a["Mounts"].toArray()) {
            const QJsonObject m = mv.toObject();
            mounts.append(QJsonObject{{"type", get(m, "Type", QString())}, {"source", get(m, "Source", QString())}, {"destination", get(m, "Destination", QString())},
                                      {"mode", get(m, "Mode", QString())}, {"rw", get(m, "RW", false)}, {"propagation", get(m, "Propagation", QString())}});
        }
        QJsonArray log;
        const QJsonArray hl = health["Log"].toArray();
        if (py::truthy(health["Log"])) for (int i = qMax(0, hl.size() - 5); i < hl.size(); ++i) log.append(hl[i]);
        const double nano = host["NanoCpus"].toDouble();
        const QJsonObject retry = obj(get(host, "RestartPolicy", QJsonObject()));
        say(done, 200, QJsonObject{
            {"id", shortId(a)}, {"name", containerName(a)}, {"status", containerStatus(a)},
            {"image", get(config, "Image", QString())}, {"state", get(state, "Status", QString())}, {"created", shortTime(get(a, "Created", QString()))},
            {"started_at", shortTime(get(state, "StartedAt", QString()))}, {"finished_at", shortTime(get(state, "FinishedAt", QString()))},
            {"exit_code", get(state, "ExitCode", 0)}, {"restart_policy", get(retry, "Name", QStringLiteral("no"))}, {"restart_count", get(retry, "MaximumRetryCount", 0)},
            {"ports", parsePorts(get(net, "Ports", QJsonObject()))}, {"labels", orElse(get(config, "Labels", QJsonObject()), QJsonObject())},
            {"env", get(config, "Env", QJsonArray())}, {"cmd", get(config, "Cmd", QJsonArray())}, {"entrypoint", get(config, "Entrypoint", QJsonArray())},
            {"working_dir", get(config, "WorkingDir", QString())}, {"user", get(config, "User", QString())},
            {"networks", networks}, {"mounts", mounts},
            {"health", QJsonObject{{"status", get(health, "Status", QStringLiteral("none"))}, {"log", log}}},
            {"resources", QJsonObject{{"cpus", py::truthy(host["NanoCpus"]) ? QJsonValue(nano / 1e9) : QJsonValue(QJsonValue::Null)},
                                      {"memory_limit", get(host, "Memory", 0)}, {"memory_swap_limit", get(host, "MemorySwap", 0)},
                                      {"cpuset_cpus", get(host, "CpusetCpus", QString())}, {"cpu_shares", get(host, "CpuShares", 0)},
                                      {"blkio_weight", get(host, "BlkioWeight", 0)}, {"oom_score_adj", get(host, "OomScoreAdj", 0)},
                                      {"oom_kill_disable", get(host, "OomKillDisable", false)}}},
            {"hostname", get(config, "Hostname", QString())}, {"domainname", get(config, "Domainname", QString())}});
    });
}

// ------------------------------------------------------------------ doing things to a container

// The request's JSON object, {} when there is none; empty optional (and a 400 answered) when it is something else
bool bodyObject(const QJsonValue &body, QJsonObject *out, const Done &done) {
    if (body.isNull() || body.isUndefined()) {
        *out = {};
        return true;
    }
    if (!body.isObject()) {
        fail(done, QStringLiteral("the request must be a JSON object"));
        return false;
    }
    *out = body.toObject();
    return true;
}

// Look the container up, then ask the Engine to do `method path` on its full id (what the SDK does); `after(response)` gets the answer
void onContainer(const QString &ref, const QString &method, const QString &verb, const engine::Query &query, const QByteArray &payload, int idleMs, const Done &done,
                 std::function<void(const QJsonObject &c)> success) {
    oneContainer(ref, [=](QJsonObject c, QString err) {
        if (!err.isEmpty()) return fail(done, err);
        const QString id = c["Id"].toString();
        const QString path = QStringLiteral("/containers/%1").arg(engine::quote(id)) + (verb.isEmpty() ? QString() : QStringLiteral("/") + verb);
        engine::request(method, path, query, payload, idleMs, [=](const Response &r) {
            if (!r.ok()) return fail(done, apiError(r, QStringLiteral("Container %1").arg(ref)));
            success(c);
        });
    });
}

void simpleAction(const QString &ref, const QString &action, const engine::Query &query, int idleMs, const Done &done) {
    const QString verb = action == QLatin1String("remove") ? QString() : action;
    onContainer(ref, action == QLatin1String("remove") ? QStringLiteral("DELETE") : QStringLiteral("POST"), verb, query, {}, idleMs, done, [=](const QJsonObject &c) {
        say(done, 200, QJsonObject{{"ok", true}, {"action", action}, {"container", shortId(c)}});
    });
}

void setRestartPolicy(const QString &ref, const QString &policy, const Done &done) {
    static const QStringList valid{QStringLiteral("no"), QStringLiteral("always"), QStringLiteral("unless-stopped"), QStringLiteral("on-failure")};
    if (!valid.contains(policy))
        return fail(done, QStringLiteral("Invalid restart policy: %1. Must be one of {'always', 'no', 'on-failure', 'unless-stopped'}").arg(policy));
    const QByteArray payload = QJsonDocument(QJsonObject{{"RestartPolicy", QJsonObject{{"Name", policy}}}}).toJson(QJsonDocument::Compact);
    onContainer(ref, QStringLiteral("POST"), QStringLiteral("update"), {}, payload, 15000, done, [=](const QJsonObject &c) {
        say(done, 200, QJsonObject{{"ok", true}, {"container", shortId(c)}, {"restart_policy", policy}});
    });
}

// docker.utils.parse_bytes: "512m", "1g", "100", "64mb", 2048; the words of its errors are the SDK's
bool parseBytes(const QJsonValue &v, QJsonValue *out, QString *error) {
    if (v.isDouble() || v.isBool()) {
        *out = v;
        return true;
    }
    if (!v.isString()) {
        *error = QStringLiteral("unsupported value for memory");
        return false;
    }
    QString s = v.toString();
    if (s.isEmpty()) {
        *out = 0;
        return true;
    }
    if (s.size() >= 2 && s[s.size() - 2].isLetter() && s[s.size() - 1].isLetter() && (s.endsWith(QLatin1Char('b')) || s.endsWith(QLatin1Char('B')))) s.chop(1);
    QString suffix = s.right(1).toLower();
    QString digits;
    if (suffix.at(0).isDigit()) {
        digits = s;
        suffix = QStringLiteral("b");
    } else {
        digits = s.left(s.size() - 1);
    }
    static const QHash<QString, double> units{{"b", 1.0}, {"k", 1024.0}, {"m", 1024.0 * 1024}, {"g", 1024.0 * 1024 * 1024}};
    if (!units.contains(suffix)) {
        *error = QStringLiteral("The specified value for memory (%1) should specify the units. The postfix should be one of the `b` `k` `m` `g` characters").arg(v.toString());
        return false;
    }
    double d = 0;
    QString why;
    if (!py::floatFromValue(QJsonValue(digits), &d, &why)) {
        *error = QStringLiteral("Failed converting the string value for memory (%1) to an integer.").arg(digits);
        return false;
    }
    d *= units[suffix];
    if (std::isinf(d)) { *error = QStringLiteral("cannot convert float infinity to integer"); return false; }
    if (std::isnan(d)) { *error = QStringLiteral("cannot convert float NaN to integer"); return false; }
    *out = static_cast<qint64>(d);   // int(), which cuts toward zero
    return true;
}

void updateContainer(const QString &ref, const QJsonObject &changes, const Done &done) {
    for (const char *key : {"oom_score_adj", "oom_kill_disable"})
        if (changes.contains(QLatin1String(key))) return fail(done, QStringLiteral("%1 can only be chosen when a container is created").arg(QLatin1String(key)));
    oneContainer(ref, [=](QJsonObject c, QString err) {
        if (!err.isEmpty()) return fail(done, err);
        QJsonObject data;
        QJsonArray updated;
        auto bad = [&](const QString &why) { fail(done, QStringLiteral("Docker API error: ") + why); };
        struct Limit { const char *key, *name; };
        for (const Limit &l : {Limit{"cpus", "NanoCpus"}, {"memory", "Memory"}, {"memory_swap", "MemorySwap"}, {"cpuset_cpus", "CpusetCpus"}, {"cpu_shares", "CpuShares"}, {"blkio_weight", "BlkioWeight"}}) {
            const QString key = QLatin1String(l.key);
            if (!changes.contains(key)) continue;
            const QJsonValue raw = changes[key];
            QJsonValue value;
            QString why;
            if (key == QLatin1String("cpus")) {
                double d = 0;
                if (!py::floatFromValue(raw, &d, &why)) return bad(why);
                d *= 1e9;
                if (std::isinf(d)) return bad(QStringLiteral("cannot convert float infinity to integer"));
                if (std::isnan(d)) return bad(QStringLiteral("cannot convert float NaN to integer"));
                value = static_cast<qint64>(py::round(d, 0));
            } else if (key == QLatin1String("memory") || key == QLatin1String("memory_swap")) {
                if (!parseBytes(raw, &value, &why)) return bad(why);
            } else if (key == QLatin1String("cpuset_cpus")) {
                value = py::str(raw);
            } else {
                qint64 n = 0;
                if (!py::intFromValue(raw, &n, &why)) return bad(why);
                value = n;
            }
            if (!py::truthy(value)) continue;   // 0 and "" mean "leave it as it is"
            data[QLatin1String(l.name)] = value;
            updated.append(key);
        }
        if (changes.contains(QStringLiteral("restart_policy"))) {
            QJsonObject policy{{"Name", changes["restart_policy"]}};
            qint64 retries = 0;
            const QJsonValue r = changes["restart_max_retry"];
            QString why;
            if (py::truthy(r) && !py::intFromValue(r, &retries, &why)) return bad(why);
            if (changes["restart_policy"].toString() == QLatin1String("on-failure") && retries > 0) policy["MaximumRetryCount"] = retries;
            data["RestartPolicy"] = policy;
            updated.append(QStringLiteral("restart_policy"));
        }
        auto finish = [=] { say(done, 200, QJsonObject{{"ok", true}, {"container", shortId(c)}, {"updated", updated}}); };
        if (data.isEmpty()) return finish();
        engine::request(QStringLiteral("POST"), QStringLiteral("/containers/%1/update").arg(engine::quote(c["Id"].toString())), {},
                        QJsonDocument(data).toJson(QJsonDocument::Compact), 15000, [=](const Response &r) {
            if (!r.ok()) return fail(done, apiError(r, QStringLiteral("Container %1").arg(ref)));
            finish();
        });
    });
}

// ------------------------------------------------------------------ logs and commands run inside a container

// shlex.split(text) in Python's POSIX mode: words by spaces, 'single' and "double" quotes, backslash. False with Python's words when it can't be split.
bool shlexSplit(const QString &text, QStringList *words, QString *error) {
    enum { Space, Word, Single, Double, EscapeWord, EscapeDouble } state = Space;
    QString token;
    bool quoted = false;   // the word has had quotes, so even an empty one counts
    for (const QChar ch : text) {
        const bool white = ch == QLatin1Char(' ') || ch == QLatin1Char('\t') || ch == QLatin1Char('\r') || ch == QLatin1Char('\n');
        switch (state) {
        case Space:
        case Word:
            if (white) {
                if (!token.isEmpty() || quoted) words->append(token);
                token.clear();
                quoted = false;
                state = Space;
            } else if (ch == QLatin1Char('\\')) {
                state = EscapeWord;
            } else if (ch == QLatin1Char('\'')) {
                quoted = true;
                state = Single;
            } else if (ch == QLatin1Char('"')) {
                quoted = true;
                state = Double;
            } else {
                token += ch;
                state = Word;
            }
            break;
        case Single:
            if (ch == QLatin1Char('\'')) state = Word;
            else token += ch;
            break;
        case Double:
            if (ch == QLatin1Char('"')) state = Word;
            else if (ch == QLatin1Char('\\')) state = EscapeDouble;
            else token += ch;
            break;
        case EscapeWord:
            token += ch;
            state = Word;
            break;
        case EscapeDouble:   // inside double quotes a backslash only hides a quote or another backslash; otherwise it stays
            if (ch != QLatin1Char('"') && ch != QLatin1Char('\\')) token += QLatin1Char('\\');
            token += ch;
            state = Double;
            break;
        }
    }
    if (state == Single || state == Double) {
        *error = QStringLiteral("No closing quotation");
        return false;
    }
    if (state == EscapeWord || state == EscapeDouble) {
        *error = QStringLiteral("No escaped character");
        return false;
    }
    if (!token.isEmpty() || quoted) words->append(token);
    return true;
}

// datetime.fromisoformat(text).timestamp(): "2030-12-31", "2030-12-31T18:00", "2030-12-31 18:00:00.5", with "Z" or "+02:00"; a time with no zone is the machine's own
bool isoSeconds(QString text, double *out) {
    text.replace(QLatin1Char('Z'), QStringLiteral("+00:00"));
    static const QRegularExpression re(QStringLiteral(
        "^(\\d{4})-(\\d{2})-(\\d{2})(?:.(\\d{2})(?::(\\d{2})(?::(\\d{2})(?:[.,](\\d{1,6}))?)?)?(?:([+-])(\\d{2}):(\\d{2})(?::(\\d{2}))?)?)?$"),
        QRegularExpression::DotMatchesEverythingOption);
    const auto m = re.match(text);
    if (!m.hasMatch()) return false;
    const QDate date(m.captured(1).toInt(), m.captured(2).toInt(), m.captured(3).toInt());
    const int hour = m.captured(4).toInt(), minute = m.captured(5).toInt(), second = m.captured(6).toInt();
    if (!date.isValid() || hour > 23 || minute > 59 || second > 59) return false;
    double fraction = 0;
    if (!m.captured(7).isEmpty()) fraction = (m.captured(7) + QString(6 - m.captured(7).size(), QLatin1Char('0'))).toInt() / 1e6;
    const QTime time(hour, minute, second);
    if (m.captured(8).isEmpty()) {
        *out = static_cast<double>(QDateTime(date, time, Qt::LocalTime).toSecsSinceEpoch()) + fraction;
        return true;
    }
    const int offset = (m.captured(9).toInt() * 3600 + m.captured(10).toInt() * 60 + m.captured(11).toInt()) * (m.captured(8) == QLatin1String("-") ? -1 : 1);
    *out = static_cast<double>(QDateTime(date, time, Qt::UTC).toSecsSinceEpoch() - offset) + fraction;
    return true;
}

// The time of a `since` or `until`: a number of seconds, or a date. False when it is neither (`error` is the sentence for the person).
bool logTime(const QString &value, double *out, QString *error) {
    QString why;
    if (py::floatFromValue(QJsonValue(value), out, &why)) return true;
    if (isoSeconds(value, out)) return true;
    *error = QStringLiteral("'%1' isn't a time (use seconds since 1970, or a date like 2030-12-31T18:00)").arg(value);
    return false;
}

// bytes.decode("utf-8", "replace"): a damaged sequence is one U+FFFD for the part that was right (Qt writes one for each byte)
QString decodeUtf8(const QByteArray &data) {
    QList<char32_t> out;
    out.reserve(data.size());
    const int size = data.size();
    int i = 0;
    auto at = [&](int k) { return static_cast<quint8>(data[k]); };
    while (i < size) {
        const quint8 b = at(i);
        if (b < 0x80) {
            out.append(b);
            ++i;
            continue;
        }
        int need = 0;
        quint8 low = 0x80, high = 0xBF;   // what the next byte may be
        char32_t cp = 0;
        if (b >= 0xC2 && b <= 0xDF) { need = 1; cp = b & 0x1F; }
        else if (b >= 0xE0 && b <= 0xEF) { need = 2; cp = b & 0x0F; if (b == 0xE0) low = 0xA0; if (b == 0xED) high = 0x9F; }
        else if (b >= 0xF0 && b <= 0xF4) { need = 3; cp = b & 0x07; if (b == 0xF0) low = 0x90; if (b == 0xF4) high = 0x8F; }
        else { out.append(0xFFFD); ++i; continue; }
        int used = 1;
        bool whole = true;
        for (int k = 0; k < need; ++k) {
            if (i + used >= size || at(i + used) < low || at(i + used) > high) { whole = false; break; }
            cp = (cp << 6) | (at(i + used) & 0x3F);
            low = 0x80;
            high = 0xBF;
            ++used;
        }
        out.append(whole ? cp : char32_t(0xFFFD));
        i += used;
    }
    return QString::fromUcs4(out.constData(), out.size());
}

// What a stream of frames says, in order, stdout and stderr together: 8 bytes (which stream, three zeros, the length) then that many bytes.
// A container with a terminal sends no frames, only the bytes.
QString streamText(const QByteArray &data, bool tty) {
    if (tty) return decodeUtf8(data);
    QByteArray text;
    int at = 0;
    while (data.size() - at >= 8) {
        const quint32 size = (static_cast<quint8>(data[at + 4]) << 24) | (static_cast<quint8>(data[at + 5]) << 16) | (static_cast<quint8>(data[at + 6]) << 8) | static_cast<quint8>(data[at + 7]);
        at += 8;
        text += data.mid(at, static_cast<int>(size));
        at += static_cast<int>(size);
    }
    return decodeUtf8(text);
}

void containerLogs(const QString &ref, qint64 tail, const QString &since, const QString &until, const Done &done) {
    double start = 0, end = 0;
    QString problem;
    if (!since.isEmpty() && !logTime(since, &start, &problem)) return fail(done, problem);
    if (!until.isEmpty() && !logTime(until, &end, &problem)) return fail(done, problem);
    oneContainer(ref, [=](QJsonObject c, QString err) {
        if (!err.isEmpty()) return fail(done, err);
        auto refuse = [&](const char *which) { fail(done, QStringLiteral("Docker API error: %1 value should be datetime or positive int/float, not <class 'float'>").arg(QLatin1String(which))); };
        if (!since.isEmpty() && !(start > 0)) return refuse("since");
        if (!until.isEmpty() && !(end > 0)) return refuse("until");
        if (!obj(c["Config"]).contains(QStringLiteral("Tty"))) return fail(done, QStringLiteral("Docker API error: 'Tty'"));
        const bool tty = obj(c["Config"])["Tty"].toBool();
        engine::Query q{{QStringLiteral("stderr"), QStringLiteral("1")}, {QStringLiteral("stdout"), QStringLiteral("1")}, {QStringLiteral("timestamps"), QStringLiteral("1")},
                        {QStringLiteral("follow"), QStringLiteral("0")}, {QStringLiteral("tail"), QString::number(tail)}};
        if (!since.isEmpty()) q.append({QStringLiteral("since"), py::floatRepr(start)});
        if (!until.isEmpty()) q.append({QStringLiteral("until"), py::floatRepr(end)});
        engine::request(QStringLiteral("GET"), QStringLiteral("/containers/%1/logs").arg(engine::quote(c["Id"].toString())), q, {}, 15000, [=](const Response &r) {
            if (!r.ok()) return fail(done, apiError(r, QStringLiteral("Container %1").arg(ref)));
            say(done, 200, QJsonObject{{"logs", streamText(r.body, tty)}, {"timestamp", nowSeconds()}});
        });
    });
}

void execInContainer(const QString &ref, const QJsonValue &cmd, bool detach, bool tty, const QString &user, const Done &done) {
    oneContainer(ref, [=](QJsonObject c, QString err) {
        if (!err.isEmpty()) return fail(done, err);
        QJsonArray words;
        if (cmd.isString()) {
            QStringList split;
            QString why;
            if (!shlexSplit(cmd.toString(), &split, &why)) return fail(done, QStringLiteral("Docker API error: ") + why);
            words = QJsonArray::fromStringList(split);
        } else {
            words = cmd.toArray();
        }
        const QString id = c["Id"].toString();
        const QByteArray create = QJsonDocument(QJsonObject{{"Container", id}, {"User", user}, {"Privileged", false}, {"Tty", tty}, {"AttachStdin", false},
                                                            {"AttachStdout", true}, {"AttachStderr", true}, {"Cmd", words}}).toJson(QJsonDocument::Compact);
        engine::request(QStringLiteral("POST"), QStringLiteral("/containers/%1/exec").arg(engine::quote(id)), {}, create, 15000, [=](const Response &made) {
            if (!made.ok()) return fail(done, apiError(made, QStringLiteral("Container %1").arg(ref)));
            const QString execId = obj(made.json())["Id"].toString();
            const QByteArray start = QJsonDocument(QJsonObject{{"Tty", tty}, {"Detach", detach}}).toJson(QJsonDocument::Compact);
            engine::request(QStringLiteral("POST"), QStringLiteral("/exec/%1/start").arg(engine::quote(execId)), {}, start, 15000, [=](const Response &ran) {
                if (!ran.ok()) return fail(done, apiError(ran, QStringLiteral("Container %1").arg(ref)));
                if (detach) return say(done, 200, QJsonObject{{"ok", true}, {"exec_id", execId}, {"detach", true}});
                const QString output = streamText(ran.body, tty);
                engine::get(QStringLiteral("/exec/%1/json").arg(engine::quote(execId)), [=](const Response &info) {
                    if (!info.ok()) return fail(done, apiError(info, QStringLiteral("Container %1").arg(ref)));
                    say(done, 200, QJsonObject{{"output", output}, {"exit_code", get(obj(info.json()), "ExitCode", 0)}, {"detach", false}});
                });
            });
        });
    });
}

// ------------------------------------------------------------------ images, networks, volumes, disk use

QString imageShortId(const QString &id) { return id.startsWith(QLatin1String("sha256:")) ? id.left(19) : id.left(12); }

void listImages(Done done) {
    engine::get(QStringLiteral("/images/json"), [done](const Response &list) {
        if (!list.ok()) return fail(done, QStringLiteral("Failed to list images: ") + list.failure());
        std::vector<std::pair<QString, engine::Query>> gets;
        for (const QJsonValue &i : list.json().toArray()) gets.push_back({QStringLiteral("/images/%1/json").arg(engine::quote(i.toObject()["Id"].toString())), {}});
        engine::all(gets, [done](std::vector<Response> answers) {
            QJsonArray rows;
            for (const Response &r : answers) {
                if (!r.ok()) return fail(done, QStringLiteral("Failed to list images: ") + r.failure());
                const QJsonObject a = r.json().toObject();
                // a missing RepoTags is one untagged row; an empty list is no row at all
                const QJsonArray tags = a.contains(QStringLiteral("RepoTags")) ? a["RepoTags"].toArray() : QJsonArray{QStringLiteral("<none>:<none>")};
                for (const QJsonValue &tag : tags)
                    rows.append(QJsonObject{{"id", imageShortId(a["Id"].toString())}, {"repo_tags", QJsonArray{tag}},
                                            {"size_mb", py::round(get(a, "Size", 0).toDouble() / 1024 / 1024, 1)}, {"created", shortTime(get(a, "Created", QString()))}});
            }
            say(done, 200, rows);
        });
    }, {{QStringLiteral("only_ids"), QStringLiteral("0")}, {QStringLiteral("all"), QStringLiteral("0")}});
}

void listNetworks(Done done) {
    engine::get(QStringLiteral("/networks"), [done](const Response &r) {
        if (!r.ok()) return fail(done, QStringLiteral("Failed to list networks: ") + r.failure());
        QJsonArray rows;
        for (const QJsonValue &nv : r.json().toArray()) {
            const QJsonObject n = nv.toObject();
            QJsonArray containers;
            for (const QString &k : obj(get(n, "Containers", QJsonObject())).keys()) containers.append(k);
            rows.append(QJsonObject{{"id", n["Id"].toString().left(12)}, {"name", get(n, "Name", QString())}, {"driver", get(n, "Driver", QString())},
                                    {"scope", get(n, "Scope", QString())}, {"containers", containers}});
        }
        say(done, 200, rows);
    }, {{QStringLiteral("filters"), QStringLiteral("{}")}});
}

void listVolumes(Done done) {
    engine::get(QStringLiteral("/volumes"), [done](const Response &r) {
        if (!r.ok()) return fail(done, QStringLiteral("Failed to list volumes: ") + r.failure());
        const QJsonArray vols = obj(r.json())["Volumes"].toArray();
        std::vector<std::pair<QString, engine::Query>> gets;
        for (const QJsonValue &v : vols) gets.push_back({QStringLiteral("/volumes/%1").arg(engine::quote(v.toObject()["Name"].toString())), {}});
        engine::all(gets, [done, vols](std::vector<Response> answers) {
            QJsonArray rows;
            for (int i = 0; i < vols.size(); ++i) {
                const QJsonObject v = vols[i].toObject();
                double size = 0;   // the size is a bonus: whatever goes wrong looking it up, the volume is still listed
                if (answers[i].ok()) {
                    const QJsonObject usage = obj(answers[i].json())["UsageData"].toObject();
                    if (usage.contains(QStringLiteral("Size"))) size = usage["Size"].toDouble();
                }
                rows.append(QJsonObject{{"name", v["Name"]}, {"driver", get(v, "Driver", QString())}, {"mountpoint", get(v, "Mountpoint", QString())},
                                        {"size_mb", py::round(size / 1024 / 1024, 1)}});
            }
            say(done, 200, rows);
        });
    });
}

void systemDf(Done done) {
    engine::get(QStringLiteral("/system/df"), [done](const Response &r) {
        if (!r.ok()) return fail(done, QStringLiteral("Docker system df failed: ") + r.failure());
        const QJsonObject df = obj(r.json());
        const QJsonArray images = df["Images"].toArray(), containers = df["Containers"].toArray(), volumes = df["Volumes"].toArray(), cache = df["BuildCache"].toArray();
        double imageSum = 0, containerSum = 0, volumeSum = 0, cacheSum = 0;
        for (const QJsonValue &i : images) imageSum += i.toObject()["Size"].toDouble();
        for (const QJsonValue &c : containers) containerSum += c.toObject()["SizeRw"].toDouble();
        for (const QJsonValue &v : volumes) volumeSum += v.toObject()["UsageData"].toObject()["Size"].toDouble();
        for (const QJsonValue &b : cache) cacheSum += b.toObject()["Size"].toDouble();
        say(done, 200, QJsonObject{{"images_size", df["LayersSize"].toDouble() != 0 ? df["LayersSize"].toDouble() : imageSum},
                                   {"containers_size", containerSum}, {"volumes_size", volumeSum}, {"build_cache_size", cacheSum},
                                   {"images", images.size()}, {"containers", containers.size()}, {"volumes", volumes.size()}, {"build_cache", cache.size()}});
    });
}

// ------------------------------------------------------------------ the login Docker keeps for registries

QString hostOf(QString url) {
    url.replace(QLatin1String("http://"), QString()).replace(QLatin1String("https://"), QString());
    return url.section(QLatin1Char('/'), 0, 0);
}

QString indexName(const QString &name) {   // docker.utils: "https://index.docker.io/v1/" and "index.docker.io" are "docker.io"
    const QString host = hostOf(name);
    return host == QLatin1String("index.docker.io") ? QStringLiteral("docker.io") : host;
}

// The registry a repository lives on, as the SDK works it out ("nginx" and "ann/app" are Docker Hub; "ghcr.io/o/a" is ghcr.io); false with its words when the name is not one
bool registryOf(const QString &repository, QString *registry, QString *error) {
    if (repository.contains(QLatin1String("://"))) {
        *error = QStringLiteral("Repository name cannot contain a scheme (%1)").arg(repository);
        return false;
    }
    const int slash = repository.indexOf(QLatin1Char('/'));
    QString index = QStringLiteral("docker.io");
    if (slash >= 0) {
        const QString first = repository.left(slash);
        if (first.contains(QLatin1Char('.')) || first.contains(QLatin1Char(':')) || first == QLatin1String("localhost")) index = first;
    }
    if (index.startsWith(QLatin1Char('-')) || index.endsWith(QLatin1Char('-'))) {
        *error = QStringLiteral("Invalid index name (%1). Cannot begin or end with a hyphen.").arg(index);
        return false;
    }
    *registry = indexName(index);
    return true;
}

// The login for a registry out of $DOCKER_CONFIG/config.json or ~/.docker/config.json (read again for every pull; the Docker library keeps the first one it read).
// Only the "auths" section: a credential store or helper is a program this service does not run. Empty when there is none.
QJsonObject registryLogin(const QString &registry) {
    QStringList paths;
    const QString dir = qEnvironmentVariable("DOCKER_CONFIG");
    if (!dir.isEmpty()) paths << dir + QStringLiteral("/config.json");
    paths << QDir::homePath() + QStringLiteral("/.docker/config.json");
    QJsonObject auths;
    for (const QString &path : paths) {
        QFile f(path);
        if (!QFileInfo::exists(path) || !f.open(QIODevice::ReadOnly)) continue;
        auths = QJsonDocument::fromJson(f.readAll()).object()["auths"].toObject();
        break;
    }
    auto entryOf = [](const QString &key, const QJsonObject &entry) -> QJsonObject {
        if (entry.contains(QStringLiteral("identitytoken"))) return {{"IdentityToken", entry["identitytoken"]}};
        if (!entry.contains(QStringLiteral("auth"))) return {};       // "look in the credential store"
        const QByteArray plain = QByteArray::fromBase64(entry["auth"].toString().toLatin1());
        const int colon = plain.indexOf(':');
        if (colon < 0) return {};
        return {{"username", QString::fromUtf8(plain.left(colon))}, {"password", QString::fromUtf8(plain.mid(colon + 1))},
                {"email", get(entry, "email")}, {"serveraddress", key}};
    };
    if (auths.contains(registry)) return entryOf(registry, auths[registry].toObject());
    for (auto it = auths.begin(); it != auths.end(); ++it)
        if (indexName(it.key()) == registry) return entryOf(it.key(), it.value().toObject());
    return {};
}

// ------------------------------------------------------------------ pulling, removing and pruning

// docker.utils.convert_filters: {"dangling": false, "label": ["a"], "n": 3} -> {"dangling": ["false"], "label": ["a"], "n": ["3"]}
QByteArray convertFilters(const QJsonObject &filters) {
    QJsonObject out;
    for (auto it = filters.begin(); it != filters.end(); ++it) {
        QJsonValue v = it.value();
        if (v.isBool()) v = v.toBool() ? QStringLiteral("true") : QStringLiteral("false");
        const QJsonArray items = v.isArray() ? v.toArray() : QJsonArray{v};
        QJsonArray strings;
        for (const QJsonValue &item : items) strings.append(item.isString() ? item.toString() : py::str(item));
        out[it.key()] = strings;
    }
    return QJsonDocument(out).toJson(QJsonDocument::Compact);
}

QString flag(bool on) { return on ? QStringLiteral("True") : QStringLiteral("False"); }

void pullImage(const QString &image, const Done &done) {
    auto problem = [done](const Response &r) { fail(done, QStringLiteral("Docker pull failed: ") + r.failure()); };
    // docker.utils.parse_repository_tag: name@digest, name:tag (a colon before a slash is a registry's port), or just a name
    QString repository = image, tag;
    const int at = image.lastIndexOf(QLatin1Char('@'));
    const int colon = image.lastIndexOf(QLatin1Char(':'));
    if (at >= 0) {
        repository = image.left(at);
        tag = image.mid(at + 1);
    } else if (colon >= 0 && !image.mid(colon + 1).contains(QLatin1Char('/'))) {
        repository = image.left(colon);
        tag = image.mid(colon + 1);
    }
    if (tag.isEmpty()) tag = QStringLiteral("latest");
    QString registry, why;
    if (!registryOf(repository, &registry, &why)) return fail(done, QStringLiteral("Docker pull failed: ") + why);
    engine::Headers headers;
    const QJsonObject login = registryLogin(registry);
    if (!login.isEmpty()) headers.append({"X-Registry-Auth", QJsonDocument(login).toJson(QJsonDocument::Compact).toBase64(QByteArray::Base64UrlEncoding)});
    engine::request(QStringLiteral("POST"), QStringLiteral("/images/create"), {{QStringLiteral("tag"), tag}, {QStringLiteral("fromImage"), repository}}, {}, 15000, [=](const Response &pulled) {
        if (!pulled.ok()) return problem(pulled);
        // the progress it streams says nothing the next call does not: is the image there now
        const QString ref = repository + (tag.startsWith(QLatin1String("sha256:")) ? QStringLiteral("@") : QStringLiteral(":")) + tag;
        engine::get(QStringLiteral("/images/%1/json").arg(engine::quote(ref)), [=](const Response &r) {
            if (!r.ok()) return problem(r);
            say(done, 200, QJsonObject{{"ok", true}, {"image", image}});
        });
    }, headers);
}

void removeImage(const QString &ref, bool force, const Done &done) {
    engine::request(QStringLiteral("DELETE"), QStringLiteral("/images/%1").arg(engine::quote(ref)), {{QStringLiteral("force"), flag(force)}, {QStringLiteral("noprune"), flag(false)}}, {}, 15000,
                    [=](const Response &r) {
        if (!r.ok()) return fail(done, apiError(r, QStringLiteral("Image %1").arg(ref)));
        say(done, 200, QJsonObject{{"ok", true}, {"image", ref}});
    });
}

void pruneImages(const QJsonObject &filters, const Done &done) {
    engine::request(QStringLiteral("POST"), QStringLiteral("/images/prune"), {{QStringLiteral("filters"), QString::fromUtf8(convertFilters(filters))}}, {}, 15000, [=](const Response &r) {
        if (!r.ok()) return fail(done, QStringLiteral("Docker API error: ") + r.failure());
        const QJsonObject o = obj(r.json());
        say(done, 200, QJsonObject{{"ok", true}, {"deleted", get(o, "ImagesDeleted", QJsonArray())}, {"space_reclaimed", get(o, "SpaceReclaimed", 0)}});
    });
}

// ------------------------------------------------------------------ networks and volumes

void createNetwork(const QString &name, const QString &driver, const QJsonValue &options, const Done &done) {
    auto problem = [done](const QString &why) { fail(done, QStringLiteral("Docker create network failed: ") + why); };
    if (py::truthy(options) && !options.isObject()) return problem(QStringLiteral("options must be a dictionary"));
    const QByteArray payload = QJsonDocument(QJsonObject{{"Name", name}, {"Driver", driver}, {"Options", py::truthy(options) ? options : QJsonValue(QJsonObject())}}).toJson(QJsonDocument::Compact);
    engine::request(QStringLiteral("POST"), QStringLiteral("/networks/create"), {}, payload, 15000, [=](const Response &made) {
        if (!made.ok()) return problem(made.failure());
        const QString id = obj(made.json())["Id"].toString();
        engine::get(QStringLiteral("/networks/%1").arg(engine::quote(id)), [=](const Response &r) {
            if (!r.ok()) return problem(r.failure());
            say(done, 200, QJsonObject{{"ok", true}, {"id", obj(r.json())["Id"].toString().left(12)}, {"name", name}});
        });
    });
}

void oneNetwork(const QString &ref, std::function<void(QJsonObject, const Response &)> done) {
    engine::get(QStringLiteral("/networks/%1").arg(engine::quote(ref)), [done](const Response &r) { done(r.ok() ? obj(r.json()) : QJsonObject(), r); });
}

void removeNetwork(const QString &ref, const Done &done) {
    oneNetwork(ref, [=](QJsonObject n, const Response &found) {
        if (!found.ok()) return fail(done, apiError(found, QStringLiteral("Network %1").arg(ref)));
        engine::request(QStringLiteral("DELETE"), QStringLiteral("/networks/%1").arg(engine::quote(n["Id"].toString())), {}, {}, 15000, [=](const Response &r) {
            if (!r.ok()) return fail(done, apiError(r, QStringLiteral("Network %1").arg(ref)));
            say(done, 200, QJsonObject{{"ok", true}, {"network", ref}});
        });
    });
}

// Connect or disconnect: a 404 is the Docker library's own words, with no prefix; anything else gets "Docker API error: "
void changeNetwork(const QString &networkRef, const QString &containerRef, bool connect, const QString &ip, bool force, const Done &done) {
    auto problem = [done](const Response &r) {
        const QString words = r.failure();
        fail(done, r.status == 404 || words.contains(QLatin1String("404")) ? words : QStringLiteral("Docker API error: ") + words);
    };
    oneNetwork(networkRef, [=](QJsonObject n, const Response &found) {
        if (!found.ok()) return problem(found);
        engine::get(QStringLiteral("/containers/%1/json").arg(engine::quote(containerRef)), [=](const Response &c) {
            if (!c.ok()) return problem(c);
            QJsonObject payload{{"Container", obj(c.json())["Id"]}};
            if (connect) payload["EndpointConfig"] = ip.isEmpty() ? QJsonObject() : QJsonObject{{"IPAMConfig", QJsonObject{{"IPv4Address", ip}}}};
            else if (force) payload["Force"] = true;
            engine::request(QStringLiteral("POST"), QStringLiteral("/networks/%1/%2").arg(engine::quote(n["Id"].toString()), connect ? QStringLiteral("connect") : QStringLiteral("disconnect")),
                            {}, QJsonDocument(payload).toJson(QJsonDocument::Compact), 15000, [=](const Response &r) {
                if (!r.ok()) return problem(r);
                say(done, 200, QJsonObject{{"ok", true}, {"network", networkRef}, {"container", containerRef}});
            });
        });
    });
}

void createVolume(const QString &name, const QString &driver, const QJsonValue &options, const Done &done) {
    auto problem = [done](const QString &why) { fail(done, QStringLiteral("Docker create volume failed: ") + why); };
    if (py::truthy(options) && !options.isObject()) return problem(QStringLiteral("driver_opts must be a dictionary"));
    const QByteArray payload = QJsonDocument(QJsonObject{{"Name", name}, {"Driver", driver}, {"DriverOpts", py::truthy(options) ? options : QJsonValue(QJsonObject())}}).toJson(QJsonDocument::Compact);
    engine::request(QStringLiteral("POST"), QStringLiteral("/volumes/create"), {}, payload, 15000, [=](const Response &r) {
        if (!r.ok()) return problem(r.failure());
        say(done, 200, QJsonObject{{"ok", true}, {"name", name}});
    });
}

void removeVolume(const QString &name, const Done &done) {
    const QString path = QStringLiteral("/volumes/%1").arg(engine::quote(name));
    engine::get(path, [=](const Response &found) {
        if (!found.ok()) return fail(done, apiError(found, QStringLiteral("Volume %1").arg(name)));
        engine::request(QStringLiteral("DELETE"), path, {}, {}, 15000, [=](const Response &r) {
            if (!r.ok()) return fail(done, apiError(r, QStringLiteral("Volume %1").arg(name)));
            say(done, 200, QJsonObject{{"ok", true}, {"volume", name}});
        });
    });
}

// ------------------------------------------------------------------ the big clean-up

struct Prune {
    bool containers, images, volumes, networks, builder;
    QJsonObject out{{"ok", true}, {"containers_deleted", QJsonArray()}, {"images_deleted", QJsonArray()}};
    double reclaimed = 0;
    QStringList steps;
    int next = 0;
};

void pruneStep(std::shared_ptr<Prune> p, const Done &done) {
    if (p->next >= p->steps.size()) {
        p->out["space_reclaimed"] = p->reclaimed;
        return say(done, 200, p->out);
    }
    const QString step = p->steps[p->next++];
    engine::Query q;
    QString path = QStringLiteral("/%1/prune").arg(step);
    if (step == QLatin1String("images")) q.append({QStringLiteral("filters"), QString::fromUtf8(convertFilters({{"dangling", false}}))});
    if (step == QLatin1String("build")) path = QStringLiteral("/build/prune");
    engine::request(QStringLiteral("POST"), path, q, {}, 15000, [=](const Response &r) {
        if (!r.ok()) return fail(done, QStringLiteral("Docker system prune failed: ") + r.failure());
        const QJsonObject o = obj(r.json());
        if (step == QLatin1String("containers")) p->out["containers_deleted"] = orElse(get(o, "ContainersDeleted"), QJsonArray());
        if (step == QLatin1String("images")) p->out["images_deleted"] = orElse(get(o, "ImagesDeleted"), QJsonArray());
        if (step != QLatin1String("networks")) p->reclaimed += orElse(get(o, "SpaceReclaimed", 0), 0).toDouble();
        pruneStep(p, done);
    });
}

void systemPrune(bool containers, bool images, bool volumes, bool networks, bool builder, const Done &done) {
    auto p = std::make_shared<Prune>();
    if (containers) p->steps << QStringLiteral("containers");
    if (images) p->steps << QStringLiteral("images");
    if (networks) p->steps << QStringLiteral("networks");
    if (volumes) p->steps << QStringLiteral("volumes");
    if (builder) p->steps << QStringLiteral("build");
    pruneStep(p, done);
}

// ------------------------------------------------------------------ live stats

QJsonValue statsOf(const QJsonObject &s, const QString &id, const QString &name) {
    const QJsonObject cpu = obj(get(s, "cpu_stats", QJsonObject())), pre = obj(get(s, "precpu_stats", QJsonObject()));
    const double cpuDelta = obj(cpu["cpu_usage"])["total_usage"].toDouble() - obj(pre["cpu_usage"])["total_usage"].toDouble();
    const double systemDelta = cpu["system_cpu_usage"].toDouble() - pre["system_cpu_usage"].toDouble();
    double ncpu = cpu["online_cpus"].toDouble();
    if (ncpu == 0) ncpu = obj(cpu["cpu_usage"])["percpu_usage"].toArray().size();
    if (ncpu == 0) ncpu = 1;
    double cpuPercent = 0;
    if (systemDelta > 0 && cpuDelta > 0) cpuPercent = (cpuDelta / systemDelta) * ncpu * 100;

    const QJsonObject mem = obj(get(s, "memory_stats", QJsonObject())), memStats = obj(mem["stats"]);
    double cache = memStats["inactive_file"].toDouble();
    if (cache == 0) cache = memStats["cache"].toDouble();
    const double usage = qMax(mem["usage"].toDouble() - cache, 0.0), limit = mem["limit"].toDouble();
    const double memPercent = limit > 0 ? usage / limit * 100 : 0.0;

    double rx = 0, tx = 0;
    const QJsonObject nets = obj(s["networks"]);
    for (auto it = nets.begin(); it != nets.end(); ++it) {
        rx += it.value().toObject()["rx_bytes"].toDouble();
        tx += it.value().toObject()["tx_bytes"].toDouble();
    }
    double read = 0, write = 0;
    for (const QJsonValue &bv : obj(s["blkio_stats"])["io_service_bytes_recursive"].toArray()) {
        const QJsonObject b = bv.toObject();
        if (b["op"].toString() == QLatin1String("Read")) read += b["value"].toDouble();
        else if (b["op"].toString() == QLatin1String("Write")) write += b["value"].toDouble();
    }
    const double mb = 1024.0 * 1024.0;
    return QJsonObject{{"id", id}, {"name", name}, {"cpu_percent", py::round(cpuPercent, 1)}, {"memory_usage_mb", py::round(usage / mb, 1)},
                       {"memory_limit_mb", py::round(limit / mb, 1)}, {"memory_percent", py::round(memPercent, 1)},
                       {"network_rx_mb", py::round(rx / mb, 1)}, {"network_tx_mb", py::round(tx / mb, 1)},
                       {"block_read_mb", py::round(read / mb, 1)}, {"block_write_mb", py::round(write / mb, 1)},
                       {"pids", get(obj(s["pids_stats"]), "current", 0)}, {"timestamp", nowSeconds()}};
}

// One answer shared by whoever asks within two seconds, and one trip to the Engine at a time (the Python service holds a lock)
struct StatsCache {
    double at = 0;
    QJsonArray data;
    bool busy = false;
    QList<Done> waiting;
};
StatsCache &statsCache() {
    static StatsCache c;
    return c;
}

void finishStats(const QJsonArray &rows, const QString &err) {
    StatsCache &c = statsCache();
    if (err.isEmpty()) {
        c.at = nowSeconds();
        c.data = rows;
    }
    c.busy = false;
    const QList<Done> waiting = c.waiting;
    c.waiting.clear();
    for (const Done &d : waiting) err.isEmpty() ? say(d, 200, rows) : fail(d, err);
}

void containerStats(Done done) {
    StatsCache &c = statsCache();
    if (c.busy) {
        c.waiting.append(done);
        return;
    }
    if (nowSeconds() - c.at < 2.0) return say(done, 200, c.data);
    c.busy = true;
    c.waiting.append(done);
    inspectAll(false, [](QList<QJsonObject> running, QString err) {
        if (!err.isEmpty()) return finishStats({}, QStringLiteral("Failed to get stats: ") + err);
        std::vector<std::pair<QString, engine::Query>> gets;
        for (const QJsonObject &a : running) gets.push_back({QStringLiteral("/containers/%1/stats").arg(a["Id"].toString()), {{QStringLiteral("stream"), QStringLiteral("False")}}});
        engine::all(gets, [running](std::vector<Response> answers) {
            QJsonArray rows;
            for (size_t i = 0; i < answers.size(); ++i)   // a container whose numbers can't be had is left out
                if (answers[i].ok() && answers[i].json().isObject()) rows.append(statsOf(answers[i].json().toObject(), shortId(running[i]), containerName(running[i])));
            finishStats(rows, QString());
        });
    });
}

// ------------------------------------------------------------------ the Docker service itself

QString initSystem() {
    if (!QStandardPaths::findExecutable(QStringLiteral("systemctl")).isEmpty()) return QStringLiteral("systemd");
    if (!QStandardPaths::findExecutable(QStringLiteral("rc-service")).isEmpty()) return QStringLiteral("openrc");
    return {};
}

QString runOut(const QString &program, const QStringList &args, int timeoutMs) {
    const auto o = tools::runSeparate(program, args, timeoutMs);
    return o ? o->out : QString();
}

QJsonObject daemonState() {
    const QString init = initSystem();
    bool running = false, socketActive = false, enabled = false;
    if (init == QLatin1String("systemd")) {
        auto q = [](const char *verb, const char *unit) { return runOut(QStringLiteral("systemctl"), {QLatin1String(verb), QLatin1String(unit)}, 5000).trimmed(); };
        running = q("is-active", "docker") == QLatin1String("active");
        socketActive = q("is-active", "docker.socket") == QLatin1String("active");
        enabled = q("is-enabled", "docker") == QLatin1String("enabled") || q("is-enabled", "docker.socket") == QLatin1String("enabled");   // at boot, or through its socket
    } else if (init == QLatin1String("openrc")) {
        running = runOut(QStringLiteral("rc-service"), {QStringLiteral("docker"), QStringLiteral("status")}, 5000).contains(QLatin1String("started"));
        enabled = runOut(QStringLiteral("rc-update"), {QStringLiteral("show"), QStringLiteral("default")}, 5000).contains(QLatin1String("docker"));
    }
    return {{"running", running}, {"socket_active", socketActive}, {"enabled", enabled}, {"init", init.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(init)}};
}

// start/stop act now; enable/disable control start-at-boot. docker.socket goes along (left enabled, a `docker` call after boot would start the daemon again;
// left running, stopping the service would be undone at once) but is best-effort: some distros have no such unit.
QString daemonControl(const QString &action) {
    const QString init = initSystem();
    if (init.isEmpty()) return QStringLiteral("No supported init system found");
    QList<QStringList> cmds;
    if (init == QLatin1String("systemd")) {
        const QStringList sc{QStringLiteral("systemctl")};
        auto c = [&](const char *verb, const char *unit) { return QStringList{QStringLiteral("systemctl"), QLatin1String(verb), QLatin1String(unit)}; };
        if (action == QLatin1String("start")) cmds = {c("start", "docker.socket"), c("start", "docker")};
        if (action == QLatin1String("stop")) cmds = {c("stop", "docker"), c("stop", "docker.socket")};
        if (action == QLatin1String("enable")) cmds = {c("enable", "docker"), c("enable", "docker.socket")};
        if (action == QLatin1String("disable")) cmds = {c("disable", "docker"), c("disable", "docker.socket")};
    } else {
        if (action == QLatin1String("start")) cmds = {{"rc-service", "docker", "start"}};
        if (action == QLatin1String("stop")) cmds = {{"rc-service", "docker", "stop"}};
        if (action == QLatin1String("enable")) cmds = {{"rc-update", "add", "docker", "default"}};
        if (action == QLatin1String("disable")) cmds = {{"rc-update", "del", "docker", "default"}};
    }
    for (const QStringList &cmd : cmds) {
        const bool optional = cmd.last() == QLatin1String("docker.socket");
        const auto o = tools::runSeparate(cmd.first(), cmd.mid(1), 30000);
        if (!o) {
            if (optional) continue;
            return QStringLiteral("Docker %1 failed: %2 did not run").arg(action, cmd.first());
        }
        if (o->code != 0 && !optional) return QStringLiteral("Docker %1 failed: %2").arg(action, (o->err.isEmpty() ? o->out : o->err).trimmed());
    }
    return {};
}

void available(Done done) {
    engine::get(QStringLiteral("/_ping"), [done](const Response &r) { say(done, 200, QJsonObject{{"available", r.ok() && r.body.trimmed() == "OK"}}); });
}

}  // namespace

void handle(const QString &method, const QStringList &seg, const QUrlQuery &query, const QJsonValue &body, Done done) {
    auto is = [&](const char *m) { return method == QLatin1String(m); };
    auto wrong = [&] { fail(done, QStringLiteral("method not allowed"), 405); };
    const QString what = seg.value(3);
    const int n = seg.size();
    if (what == QLatin1String("containers") && n == 4) {
        if (!is("GET")) return wrong();
        const bool all = !query.hasQueryItem(QStringLiteral("all")) || query.queryItemValue(QStringLiteral("all"), QUrl::FullyDecoded).toLower() == QLatin1String("true");
        return listContainers(all, done);
    }
    if (what == QLatin1String("containers") && n == 5) return is("GET") ? inspectContainer(seg[4], done) : wrong();
    if (what == QLatin1String("containers") && n == 6 && seg[5] == QLatin1String("details")) return is("GET") ? containerDetails(seg[4], done) : wrong();
    if (what == QLatin1String("containers") && n == 6 && seg[5] == QLatin1String("logs")) {
        if (!is("GET")) return wrong();
        qint64 tail = 100;
        if (query.hasQueryItem(QStringLiteral("tail"))) {
            QString why;
            if (!py::intFromValue(QJsonValue(query.queryItemValue(QStringLiteral("tail"), QUrl::FullyDecoded)), &tail, &why)) return fail(done, QStringLiteral("tail must be a whole number"));
        }
        if (tail < 0) return fail(done, QStringLiteral("tail must be 0 or more"));
        return containerLogs(seg[4], tail, query.queryItemValue(QStringLiteral("since"), QUrl::FullyDecoded), query.queryItemValue(QStringLiteral("until"), QUrl::FullyDecoded), done);
    }
    if (what == QLatin1String("containers") && n == 6 && seg[5] == QLatin1String("exec")) {
        if (!is("POST")) return wrong();
        QJsonObject b;
        if (!bodyObject(body, &b, done)) return;
        const QJsonValue cmd = b.contains(QStringLiteral("cmd")) ? b["cmd"] : QJsonValue(QJsonArray());
        if (!py::truthy(cmd)) return fail(done, QStringLiteral("cmd is required"));
        if (!cmd.isString() && !cmd.isArray()) return fail(done, QStringLiteral("cmd must be a list of words, or text"));
        return execInContainer(seg[4], cmd, py::truthy(b["detach"]), py::truthy(b["tty"]), b.contains(QStringLiteral("user")) ? py::str(b["user"]) : QString(), done);
    }
    if (what == QLatin1String("containers") && n == 6 && is("POST")) {
        const QString ref = seg[4], act = seg[5];
        QJsonObject b;
        if (act == QLatin1String("start") || act == QLatin1String("restart") || act == QLatin1String("pause") || act == QLatin1String("unpause")) {
            const bool restart = act == QLatin1String("restart");   // the SDK asks for a ten second wait and gives the call that much longer
            return simpleAction(ref, act, restart ? engine::Query{{QStringLiteral("t"), QStringLiteral("10")}} : engine::Query{}, restart ? 25000 : 15000, done);
        }
        if (act == QLatin1String("stop")) {
            if (!bodyObject(body, &b, done)) return;
            QJsonValue t = b.contains(QStringLiteral("timeout")) ? b["timeout"] : QJsonValue(query.hasQueryItem(QStringLiteral("timeout")) ? query.queryItemValue(QStringLiteral("timeout"), QUrl::FullyDecoded) : QStringLiteral("10"));
            qint64 secs = 0;
            QString why;
            if (!py::intFromValue(t, &secs, &why)) return fail(done, QStringLiteral("timeout must be a whole number"));
            if (secs < 0 || secs > 600) return fail(done, QStringLiteral("timeout must be 0-600"));
            return simpleAction(ref, act, {{QStringLiteral("t"), QString::number(secs)}}, 15000 + static_cast<int>(secs) * 1000, done);
        }
        if (act == QLatin1String("kill")) {
            if (!bodyObject(body, &b, done)) return;
            return simpleAction(ref, act, {{QStringLiteral("signal"), b.contains(QStringLiteral("signal")) ? py::str(b["signal"]) : QStringLiteral("SIGKILL")}}, 15000, done);
        }
        if (act == QLatin1String("remove")) {
            if (!bodyObject(body, &b, done)) return;
            const QString yes = QStringLiteral("True"), no = QStringLiteral("False");
            return simpleAction(ref, act, {{QStringLiteral("v"), py::truthy(b["volumes"]) ? yes : no}, {QStringLiteral("link"), no}, {QStringLiteral("force"), py::truthy(b["force"]) ? yes : no}}, 15000, done);
        }
        if (act == QLatin1String("restart-policy")) {
            if (!bodyObject(body, &b, done)) return;
            return setRestartPolicy(ref, b.contains(QStringLiteral("policy")) ? py::str(b["policy"]) : QStringLiteral("unless-stopped"), done);
        }
        if (act == QLatin1String("enable")) return setRestartPolicy(ref, QStringLiteral("always"), done);
        if (act == QLatin1String("disable")) return setRestartPolicy(ref, QStringLiteral("no"), done);
        if (act == QLatin1String("update")) {
            if (!bodyObject(body, &b, done)) return;
            return updateContainer(ref, b, done);
        }
    }
    if (what == QLatin1String("images") && n == 5 && seg[4] == QLatin1String("pull")) {
        if (!is("POST")) return wrong();
        QJsonObject b;
        if (!bodyObject(body, &b, done)) return;
        const QString image = b.contains(QStringLiteral("image")) ? py::str(b["image"]) : QString();
        if (image.isEmpty()) return fail(done, QStringLiteral("image is required"));
        return pullImage(image, done);
    }
    if (what == QLatin1String("images") && n == 5 && seg[4] == QLatin1String("prune")) {
        if (!is("POST")) return wrong();
        QJsonObject b;
        if (!bodyObject(body, &b, done)) return;
        if (!b["filters"].isNull() && !b["filters"].isUndefined() && !b["filters"].isObject()) return fail(done, QStringLiteral("filters must be a JSON object"));
        return pruneImages(obj(b["filters"]), done);
    }
    if (what == QLatin1String("images") && n == 6 && seg[5] == QLatin1String("remove")) {
        if (!is("POST")) return wrong();
        QJsonObject b;
        if (!bodyObject(body, &b, done)) return;
        return removeImage(seg[4], py::truthy(b["force"]), done);
    }
    if (what == QLatin1String("networks") && n == 4 && is("POST")) {
        QJsonObject b;
        if (!bodyObject(body, &b, done)) return;
        const QString name = b.contains(QStringLiteral("name")) ? py::str(b["name"]) : QString();
        if (name.isEmpty()) return fail(done, QStringLiteral("name is required"));
        return createNetwork(name, b.contains(QStringLiteral("driver")) ? py::str(b["driver"]) : QStringLiteral("bridge"), b.contains(QStringLiteral("options")) ? b["options"] : QJsonValue(QJsonObject()), done);
    }
    if (what == QLatin1String("networks") && n == 6 && is("POST")) {
        QJsonObject b;
        if (seg[5] == QLatin1String("remove")) return removeNetwork(seg[4], done);
        if (seg[5] == QLatin1String("connect") || seg[5] == QLatin1String("disconnect")) {
            if (!bodyObject(body, &b, done)) return;
            const QString container = b.contains(QStringLiteral("container_id")) ? py::str(b["container_id"]) : QString();
            if (container.isEmpty()) return fail(done, QStringLiteral("container_id is required"));
            return changeNetwork(seg[4], container, seg[5] == QLatin1String("connect"), b.contains(QStringLiteral("ip")) ? py::str(b["ip"]) : QString(), py::truthy(b["force"]), done);
        }
    }
    if (what == QLatin1String("volumes") && n == 4 && is("POST")) {
        QJsonObject b;
        if (!bodyObject(body, &b, done)) return;
        const QString name = b.contains(QStringLiteral("name")) ? py::str(b["name"]) : QString();
        if (name.isEmpty()) return fail(done, QStringLiteral("name is required"));
        return createVolume(name, b.contains(QStringLiteral("driver")) ? py::str(b["driver"]) : QStringLiteral("local"), b.contains(QStringLiteral("options")) ? b["options"] : QJsonValue(QJsonObject()), done);
    }
    if (what == QLatin1String("volumes") && n == 6 && seg[5] == QLatin1String("remove") && is("POST")) {
        QJsonObject b;
        if (!bodyObject(body, &b, done)) return;
        return removeVolume(seg[4], done);
    }
    if (what == QLatin1String("system") && n == 5 && seg[4] == QLatin1String("prune")) {
        if (!is("POST")) return wrong();
        QJsonObject b;
        if (!bodyObject(body, &b, done)) return;
        auto flagOf = [&](const char *key, bool dflt) { return b.contains(QLatin1String(key)) ? py::truthy(b[QLatin1String(key)]) : dflt; };
        return systemPrune(flagOf("containers", true), flagOf("images", true), flagOf("volumes", false), flagOf("networks", true), flagOf("builder", true), done);
    }
    if (what == QLatin1String("stats") && n == 4) return is("GET") ? containerStats(done) : wrong();
    if (what == QLatin1String("images") && n == 4) return is("GET") ? listImages(done) : wrong();
    if (what == QLatin1String("networks") && n == 4 && is("GET")) return listNetworks(done);
    if (what == QLatin1String("volumes") && n == 4 && is("GET")) return listVolumes(done);
    if ((what == QLatin1String("networks") || what == QLatin1String("volumes")) && n == 4) return wrong();
    if (what == QLatin1String("system") && n == 5 && seg[4] == QLatin1String("df")) return is("GET") ? systemDf(done) : wrong();
    if (what == QLatin1String("available") && n == 4) return is("GET") ? available(done) : wrong();
    if (what == QLatin1String("daemon") && n == 5 && seg[4] == QLatin1String("status")) return is("GET") ? say(done, 200, daemonState()) : wrong();
    if (what == QLatin1String("daemon") && n == 5) {
        if (!is("POST")) return wrong();
        static const QStringList actions{QStringLiteral("start"), QStringLiteral("stop"), QStringLiteral("enable"), QStringLiteral("disable")};
        if (!actions.contains(seg[4])) return fail(done, QStringLiteral("not found"), 404);
        const QString problem = daemonControl(seg[4]);
        if (!problem.isEmpty()) return fail(done, problem);
        QJsonObject out = daemonState();
        out["ok"] = true;
        return say(done, 200, out);
    }
    fail(done, QStringLiteral("not found"), 404);
}

}  // namespace docker
