#include "desktop/markedblock.h"

#include <QRegularExpression>

namespace markedBlock {

namespace {

QRegularExpression pattern(const Markers &m) {
    return QRegularExpression(QRegularExpression::escape(m.begin) + QStringLiteral("(.*?)") +
                                  QRegularExpression::escape(m.end) + QStringLiteral("\\n?"),
                              QRegularExpression::DotMatchesEverythingOption);
}

} // namespace

QString make(const Markers &markers, const QString &body) {
    return markers.begin + QLatin1Char('\n') + body + markers.end + QLatin1Char('\n');
}

bool isIn(const QString &text, const Markers &markers) { return pattern(markers).match(text).hasMatch(); }

std::optional<QString> body(const QString &text, const Markers &markers) {
    const auto m = pattern(markers).match(text);
    return m.hasMatch() ? std::optional<QString>(m.captured(1)) : std::nullopt;
}

QString replaceAll(const QString &text, const Markers &markers, const QString &replacement) {
    // not QString::replace: a backslash in the replacement would mean something
    QString out;
    qsizetype last = 0;
    auto it = pattern(markers).globalMatch(text);
    while (it.hasNext()) {
        const auto m = it.next();
        out += text.mid(last, m.capturedStart() - last) + replacement;
        last = m.capturedEnd();
    }
    return out + text.mid(last);
}

QString put(const QString &text, const Markers &markers, const QString &body) {
    const QString block = make(markers, body);
    if (isIn(text, markers)) return replaceAll(text, markers, block);
    if (text.isEmpty()) return block;
    return text + (text.endsWith(QLatin1Char('\n')) ? QString() : QStringLiteral("\n")) + QStringLiteral("\n") + block;
}

std::optional<Around> around(const QString &text, const Markers &markers) {
    const auto m = pattern(markers).match(text);
    return m.hasMatch() ? std::optional<Around>({text.left(m.capturedStart()), text.mid(m.capturedEnd())})
                        : std::nullopt;
}

} // namespace markedBlock
