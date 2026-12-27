#include "docker/exec.h"

#include "api.h"
#include "base/pyformat.h"
#include "base/timestamp.h"
#include "docker/answers.h"
#include "docker/containers.h"
#include "docker/engine.h"

#include <QDate>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>
#include <QTime>
#include <QTimeZone>

namespace docker {

namespace {

using api::Done;
using engine::Response;

// shlex.split(text) in Python's POSIX mode: words by spaces, 'single' and "double" quotes, backslash. False with
// Python's words when it can't be split.
bool shlexSplit(const QString &text, QStringList *words, QString *error) {
    enum { Space, Word, Single, Double, EscapeWord, EscapeDouble } state = Space;
    QString token;
    bool quoted = false; // the word has had quotes, so even an empty one counts
    for (const QChar ch : text) {
        const bool white =
            ch == QLatin1Char(' ') || ch == QLatin1Char('\t') || ch == QLatin1Char('\r') || ch == QLatin1Char('\n');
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
            if (ch == QLatin1Char('\''))
                state = Word;
            else
                token += ch;
            break;
        case Double:
            if (ch == QLatin1Char('"'))
                state = Word;
            else if (ch == QLatin1Char('\\'))
                state = EscapeDouble;
            else
                token += ch;
            break;
        case EscapeWord:
            token += ch;
            state = Word;
            break;
        case EscapeDouble: // inside double quotes a backslash only hides a quote or another backslash; otherwise it
                           // stays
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

// datetime.fromisoformat(text).timestamp(): "2030-12-31", "2030-12-31T18:00", "2030-12-31 18:00:00.5", with "Z" or
// "+02:00"; a time with no zone is the machine's own
bool isoSeconds(QString text, double *out) {
    text.replace(QLatin1Char('Z'), QStringLiteral("+00:00"));
    static const QRegularExpression re(
        QStringLiteral("^(\\d{4})-(\\d{2})-(\\d{2})(?:.(\\d{2})(?::(\\d{2})(?::(\\d{2})(?:[.,](\\d{1,6}))?)?)?(?:([+-])"
                       "(\\d{2}):(\\d{2})(?::(\\d{2}))?)?)?$"),
        QRegularExpression::DotMatchesEverythingOption);
    const auto m = re.match(text);
    if (!m.hasMatch()) return false;
    const QDate date(m.captured(1).toInt(), m.captured(2).toInt(), m.captured(3).toInt());
    const int hour = m.captured(4).toInt(), minute = m.captured(5).toInt(), second = m.captured(6).toInt();
    if (!date.isValid() || hour > 23 || minute > 59 || second > 59) return false;
    double fraction = 0;
    if (!m.captured(7).isEmpty())
        fraction = (m.captured(7) + QString(6 - m.captured(7).size(), QLatin1Char('0'))).toInt() / 1e6;
    const QTime time(hour, minute, second);
    if (m.captured(8).isEmpty()) {
        *out = static_cast<double>(QDateTime(date, time).toSecsSinceEpoch()) + fraction;
        return true;
    }
    const int offset = (m.captured(9).toInt() * 3600 + m.captured(10).toInt() * 60 + m.captured(11).toInt()) *
                       (m.captured(8) == QLatin1String("-") ? -1 : 1);
    *out = static_cast<double>(QDateTime(date, time, QTimeZone::utc()).toSecsSinceEpoch() - offset) + fraction;
    return true;
}

// The time of a `since` or `until`: a number of seconds, or a date. False when it is neither (`error` is the sentence
// for the person).
bool logTime(const QString &value, double *out, QString *error) {
    QString why;
    if (py::floatFromValue(QJsonValue(value), out, &why)) return true;
    if (isoSeconds(value, out)) return true;
    *error = QStringLiteral("'%1' isn't a time (use seconds since 1970, or a date like 2030-12-31T18:00)").arg(value);
    return false;
}

// bytes.decode("utf-8", "replace"): a damaged sequence is one U+FFFD for the part that was right (Qt writes one for
// each byte)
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
        quint8 low = 0x80, high = 0xBF; // what the next byte may be
        char32_t cp = 0;
        if (b >= 0xC2 && b <= 0xDF) {
            need = 1;
            cp = b & 0x1F;
        } else if (b >= 0xE0 && b <= 0xEF) {
            need = 2;
            cp = b & 0x0F;
            if (b == 0xE0) low = 0xA0;
            if (b == 0xED) high = 0x9F;
        } else if (b >= 0xF0 && b <= 0xF4) {
            need = 3;
            cp = b & 0x07;
            if (b == 0xF0) low = 0x90;
            if (b == 0xF4) high = 0x8F;
        } else {
            out.append(0xFFFD);
            ++i;
            continue;
        }
        int used = 1;
        bool whole = true;
        for (int k = 0; k < need; ++k) {
            if (i + used >= size || at(i + used) < low || at(i + used) > high) {
                whole = false;
                break;
            }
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

// What a stream of frames says, in order, stdout and stderr together: 8 bytes (which stream, three zeros, the length)
// then that many bytes. A container with a terminal sends no frames, only the bytes.
QString streamText(const QByteArray &data, bool tty) {
    if (tty) return decodeUtf8(data);
    QByteArray text;
    int at = 0;
    while (data.size() - at >= 8) {
        const quint32 size = (static_cast<quint8>(data[at + 4]) << 24) | (static_cast<quint8>(data[at + 5]) << 16) |
                             (static_cast<quint8>(data[at + 6]) << 8) | static_cast<quint8>(data[at + 7]);
        at += 8;
        text += data.mid(at, static_cast<int>(size));
        at += static_cast<int>(size);
    }
    return decodeUtf8(text);
}

} // namespace

void containerLogs(const QString &ref, qint64 tail, const QString &since, const QString &until, const Done &done) {
    double start = 0, end = 0;
    QString problem;
    if (!since.isEmpty() && !logTime(since, &start, &problem)) return fail(done, problem);
    if (!until.isEmpty() && !logTime(until, &end, &problem)) return fail(done, problem);
    oneContainer(ref, [=](QJsonObject c, QString err) {
        if (!err.isEmpty()) return fail(done, err);
        auto refuse = [&](const char *which) {
            fail(done, QStringLiteral(
                           "Docker API error: %1 value should be datetime or positive int/float, not <class 'float'>")
                           .arg(QLatin1String(which)));
        };
        if (!since.isEmpty() && !(start > 0)) return refuse("since");
        if (!until.isEmpty() && !(end > 0)) return refuse("until");
        if (!obj(c["Config"]).contains(QStringLiteral("Tty")))
            return fail(done, QStringLiteral("Docker API error: 'Tty'"));
        const bool tty = obj(c["Config"])["Tty"].toBool();
        engine::Query q{{QStringLiteral("stderr"), QStringLiteral("1")},
                        {QStringLiteral("stdout"), QStringLiteral("1")},
                        {QStringLiteral("timestamps"), QStringLiteral("1")},
                        {QStringLiteral("follow"), QStringLiteral("0")},
                        {QStringLiteral("tail"), QString::number(tail)}};
        if (!since.isEmpty()) q.append({QStringLiteral("since"), py::floatRepr(start)});
        if (!until.isEmpty()) q.append({QStringLiteral("until"), py::floatRepr(end)});
        engine::request(
            QStringLiteral("GET"), QStringLiteral("/containers/%1/logs").arg(engine::quote(c["Id"].toString())), q, {},
            15000, [=](const Response &r) {
                if (!r.ok()) return fail(done, apiError(r, QStringLiteral("Container %1").arg(ref)));
                say(done, 200, QJsonObject{{"logs", streamText(r.body, tty)}, {"timestamp", timestamp::now()}});
            });
    });
}

void execInContainer(const QString &ref, const QJsonValue &cmd, bool detach, bool tty, const QString &user,
                     const Done &done) {
    oneContainer(ref, [=](QJsonObject c, QString err) {
        if (!err.isEmpty()) return fail(done, err);
        QJsonArray words;
        if (cmd.isString()) {
            QStringList split;
            QString why;
            if (!shlexSplit(cmd.toString(), &split, &why))
                return fail(done, QStringLiteral("Docker API error: ") + why);
            words = QJsonArray::fromStringList(split);
        } else {
            words = cmd.toArray();
        }
        const QString id = c["Id"].toString();
        const QByteArray create = compact(QJsonObject{{"Container", id},
                                                      {"User", user},
                                                      {"Privileged", false},
                                                      {"Tty", tty},
                                                      {"AttachStdin", false},
                                                      {"AttachStdout", true},
                                                      {"AttachStderr", true},
                                                      {"Cmd", words}});
        engine::request(
            QStringLiteral("POST"), QStringLiteral("/containers/%1/exec").arg(engine::quote(id)), {}, create, 15000,
            [=](const Response &made) {
                if (!made.ok()) return fail(done, apiError(made, QStringLiteral("Container %1").arg(ref)));
                const QString execId = obj(made.json())["Id"].toString();
                const QByteArray start = compact(QJsonObject{{"Tty", tty}, {"Detach", detach}});
                engine::request(
                    QStringLiteral("POST"), QStringLiteral("/exec/%1/start").arg(engine::quote(execId)), {}, start,
                    15000, [=](const Response &ran) {
                        if (!ran.ok()) return fail(done, apiError(ran, QStringLiteral("Container %1").arg(ref)));
                        if (detach)
                            return say(done, 200, QJsonObject{{"ok", true}, {"exec_id", execId}, {"detach", true}});
                        const QString output = streamText(ran.body, tty);
                        engine::get(QStringLiteral("/exec/%1/json").arg(engine::quote(execId)),
                                    [=](const Response &info) {
                                        if (!info.ok())
                                            return fail(done, apiError(info, QStringLiteral("Container %1").arg(ref)));
                                        say(done, 200,
                                            QJsonObject{{"output", output},
                                                        {"exit_code", get(obj(info.json()), "ExitCode", 0)},
                                                        {"detach", false}});
                                    });
                    });
            });
    });
}

} // namespace docker
