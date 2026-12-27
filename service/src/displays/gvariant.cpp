#include "displays/gvariant.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>

#include <cmath>

namespace gvariant {

namespace {

// The type words, the `@type ` marks and the variant brackets go; a quoted string stays as it is, `true` and `false`
// get Python's capitals
QString strip(const QString &text) {
    static const QRegularExpression token(
        QStringLiteral("('(?:[^'\\\\]|\\\\.)*'|\"(?:[^\"\\\\]|\\\\.)*\")|\\b(?:byte|u?int(?:16|32|64)|double|"
                       "objectpath|signature|handle)\\s+|@[a-z(){}]+\\s+|[<>]|\\btrue\\b|\\bfalse\\b"),
        QRegularExpression::UseUnicodePropertiesOption);
    QString out;
    qsizetype last = 0;
    auto it = token.globalMatch(text);
    while (it.hasNext()) {
        const auto m = it.next();
        out += text.mid(last, m.capturedStart() - last);
        if (m.capturedStart(1) >= 0)
            out += m.captured(1);
        else if (m.captured(0) == QLatin1String("true"))
            out += QStringLiteral("True");
        else if (m.captured(0) == QLatin1String("false"))
            out += QStringLiteral("False");
        last = m.capturedEnd();
    }
    return out + text.mid(last);
}

// A Python literal: numbers, strings, True, False, None, tuples, lists and dictionaries
struct Nest {
    explicit Nest(int &n) : m_n(n) { ++m_n; }
    ~Nest() { --m_n; }
    int &m_n;
};

class Reader {
public:
    explicit Reader(const QString &t) : m_t(t) {}

    std::optional<QJsonValue> all() {
        skip();
        auto v = value(0);
        if (!v) return std::nullopt;
        if (eat(QLatin1Char(','))) { // `1, 2` is a tuple without its brackets
            QJsonArray items{*v};
            while (true) {
                skip();
                if (end()) break;
                const auto next = value(0);
                if (!next) return std::nullopt;
                items.append(*next);
                if (!eat(QLatin1Char(','))) break;
            }
            v = QJsonValue(items);
        }
        skip();
        if (m_i != m_t.size()) return std::nullopt;
        return v;
    }

private:
    static constexpr int MAX_DEPTH = 100;
    const QString &m_t;
    qsizetype m_i = 0;
    int m_nest = 0; // how many brackets are open

    bool end() const { return m_i >= m_t.size(); }
    QChar cur() const { return m_t[m_i]; }
    void skip() {
        while (!end()) {
            if (cur().isSpace() && (m_nest > 0 || (cur() != QLatin1Char('\n') && cur() != QLatin1Char('\r'))))
                ++m_i; // outside brackets a line end ends the expression
            else if (cur() == QLatin1Char('\\') && m_i + 1 < m_t.size() && m_t[m_i + 1] == QLatin1Char('\n'))
                m_i += 2; // a line continuation
            else
                break;
        }
    }
    bool eat(QChar c) {
        skip();
        if (!end() && cur() == c) {
            ++m_i;
            return true;
        }
        return false;
    }

    std::optional<QJsonValue> value(int depth) {
        if (depth > MAX_DEPTH) return std::nullopt;
        skip();
        if (end()) return std::nullopt;
        const QChar c = cur();
        if (c == QLatin1Char('(')) return tuple(depth);
        if (c == QLatin1Char('[')) return list(depth);
        if (c == QLatin1Char('{')) return dict(depth);
        if (c == QLatin1Char('\'') || c == QLatin1Char('"')) {
            auto s = string();
            while (s) { // 'a' 'b' is 'ab'
                skip();
                if (end() || (cur() != QLatin1Char('\'') && cur() != QLatin1Char('"'))) break;
                const auto more = string();
                if (!more) return std::nullopt;
                *s += *more;
            }
            return s ? std::optional<QJsonValue>(*s) : std::nullopt;
        }
        if (c.isDigit() || c == QLatin1Char('.') || c == QLatin1Char('-') || c == QLatin1Char('+')) return number();
        if (c.isLetter() || c == QLatin1Char('_')) {
            qsizetype j = m_i;
            while (j < m_t.size() && (m_t[j].isLetterOrNumber() || m_t[j] == QLatin1Char('_'))) ++j;
            const QString word = m_t.mid(m_i, j - m_i);
            m_i = j;
            if (word == QLatin1String("True")) return QJsonValue(true);
            if (word == QLatin1String("False")) return QJsonValue(false);
            if (word == QLatin1String("None")) return QJsonValue(QJsonValue::Null);
        }
        return std::nullopt;
    }

    // (): empty; (x): just x; (x,): one; (x, y): two
    std::optional<QJsonValue> tuple(int depth) {
        ++m_i;
        const Nest nest(m_nest);
        QJsonArray items;
        bool comma = false;
        if (eat(QLatin1Char(')'))) return QJsonValue(items);
        while (true) {
            const auto v = value(depth + 1);
            if (!v) return std::nullopt;
            items.append(*v);
            if (eat(QLatin1Char(','))) {
                comma = true;
                if (eat(QLatin1Char(')'))) break;
                continue;
            }
            if (eat(QLatin1Char(')'))) break;
            return std::nullopt;
        }
        if (items.size() == 1 && !comma) return items.first();
        return QJsonValue(items);
    }

    std::optional<QJsonValue> list(int depth) {
        ++m_i;
        const Nest nest(m_nest);
        QJsonArray items;
        if (eat(QLatin1Char(']'))) return QJsonValue(items);
        while (true) {
            const auto v = value(depth + 1);
            if (!v) return std::nullopt;
            items.append(*v);
            if (eat(QLatin1Char(','))) {
                if (eat(QLatin1Char(']'))) break;
                continue;
            }
            if (eat(QLatin1Char(']'))) break;
            return std::nullopt;
        }
        return QJsonValue(items);
    }

    std::optional<QJsonValue> dict(int depth) {
        ++m_i;
        const Nest nest(m_nest);
        QJsonObject items;
        if (eat(QLatin1Char('}'))) return QJsonValue(items);
        while (true) {
            const auto k = value(depth + 1);
            if (!k || !k->isString() || !eat(QLatin1Char(':')))
                return std::nullopt; // only text keys are looked up anywhere
            const auto v = value(depth + 1);
            if (!v) return std::nullopt;
            items.insert(k->toString(), *v);
            if (eat(QLatin1Char(','))) {
                if (eat(QLatin1Char('}'))) break;
                continue;
            }
            if (eat(QLatin1Char('}'))) break;
            return std::nullopt;
        }
        return QJsonValue(items);
    }

    // digits with single underscores between them
    bool digits(QString *into) {
        if (end() || !cur().isDigit()) return false;
        while (!end() && (cur().isDigit() || (cur() == QLatin1Char('_') && m_i + 1 < m_t.size() &&
                                              m_t[m_i + 1].isDigit() && !into->isEmpty() && into->back().isDigit()))) {
            if (cur() != QLatin1Char('_')) into->append(cur());
            ++m_i;
        }
        return true;
    }

    std::optional<QJsonValue> number() {
        QString text;
        if (cur() == QLatin1Char('-') || cur() == QLatin1Char('+')) {
            if (cur() == QLatin1Char('-')) text = QStringLiteral("-");
            ++m_i;
            skip();
        }
        if (cur() == QLatin1Char('0') && m_i + 1 < m_t.size() && QStringLiteral("xXoObB").contains(m_t[m_i + 1])) {
            const QChar kind = m_t[m_i + 1].toLower();
            const int base = kind == QLatin1Char('x') ? 16 : kind == QLatin1Char('o') ? 8 : 2;
            m_i += 2;
            QString digitsText;
            bool underscore = true; // one is allowed right after the prefix
            while (!end() && (cur().isLetterOrNumber() || cur() == QLatin1Char('_'))) {
                if (cur() == QLatin1Char('_')) {
                    if (underscore) return std::nullopt;
                    underscore = true;
                } else {
                    underscore = false;
                    digitsText += cur();
                }
                ++m_i;
            }
            bool ok = false;
            const qulonglong v = digitsText.toULongLong(&ok, base);
            if (!ok || digitsText.isEmpty() || underscore || v > (1ULL << 53)) return std::nullopt;
            return QJsonValue(
                static_cast<double>(text == QLatin1String("-") ? -static_cast<qint64>(v) : static_cast<qint64>(v)));
        }
        QString whole, frac, exp;
        bool isFloat = false;
        const bool hasWhole = digits(&whole);
        if (!end() && cur() == QLatin1Char('.')) {
            isFloat = true;
            ++m_i;
            digits(&frac);
            if (!hasWhole && frac.isEmpty()) return std::nullopt;
        } else if (!hasWhole) {
            return std::nullopt;
        }
        if (!end() && (cur() == QLatin1Char('e') || cur() == QLatin1Char('E'))) {
            qsizetype save = m_i;
            ++m_i;
            QString sign;
            if (!end() && (cur() == QLatin1Char('+') || cur() == QLatin1Char('-'))) {
                sign = cur();
                ++m_i;
            }
            QString d;
            if (digits(&d)) {
                isFloat = true;
                exp = QStringLiteral("e") + sign + d;
            } else {
                m_i = save;
            }
        }
        if (!end() && (cur().isLetterOrNumber() || cur() == QLatin1Char('_')))
            return std::nullopt; // 12abc, 1j, 0x10: not a plain number
        if (!isFloat && whole.size() > 1 && whole.startsWith(QLatin1Char('0')) &&
            whole.contains(QRegularExpression(QStringLiteral("[1-9]"))))
            return std::nullopt;
        bool ok = false;
        const double v = (text + (whole.isEmpty() ? QStringLiteral("0") : whole) +
                          (isFloat && !frac.isEmpty() ? QStringLiteral(".") + frac : QString()) + exp)
                             .toDouble(&ok);
        if (!ok || std::isinf(v)) return std::nullopt;
        return QJsonValue(v);
    }

    std::optional<QString> string() {
        const QChar quote = cur();
        ++m_i;
        QString out;
        while (true) {
            if (end()) return std::nullopt;
            const QChar c = cur();
            ++m_i;
            if (c == quote) return out;
            if (c == QLatin1Char('\n')) return std::nullopt;
            if (c != QLatin1Char('\\')) {
                out += c;
                continue;
            }
            if (end()) return std::nullopt;
            const QChar e = cur();
            ++m_i;
            switch (e.unicode()) {
            case '\n': break; // a line continuation
            case '\\': out += QLatin1Char('\\'); break;
            case '\'': out += QLatin1Char('\''); break;
            case '"': out += QLatin1Char('"'); break;
            case 'a': out += QChar(7); break;
            case 'b': out += QChar(8); break;
            case 'f': out += QChar(12); break;
            case 'n': out += QLatin1Char('\n'); break;
            case 'r': out += QLatin1Char('\r'); break;
            case 't': out += QLatin1Char('\t'); break;
            case 'v': out += QChar(11); break;
            case 'x':
            case 'u':
            case 'U': {
                const int n = e == QLatin1Char('x') ? 2 : e == QLatin1Char('u') ? 4 : 8;
                if (m_i + n > m_t.size()) return std::nullopt;
                bool ok = false;
                const uint code = m_t.mid(m_i, n).toUInt(&ok, 16);
                if (!ok || m_t.mid(m_i, n).contains(QRegularExpression(QStringLiteral("[^0-9a-fA-F]"))) ||
                    code > 0x10FFFF)
                    return std::nullopt;
                m_i += n;
                out += QString::fromUcs4(reinterpret_cast<const char32_t *>(&code), 1);
                break;
            }
            case 'N': return std::nullopt; // a character by its name: not supported
            default:
                if (e >= QLatin1Char('0') && e <= QLatin1Char('7')) { // up to three octal digits
                    uint code = static_cast<uint>(e.unicode() - '0');
                    for (int k = 0; k < 2 && !end() && cur() >= QLatin1Char('0') && cur() <= QLatin1Char('7'); ++k) {
                        code = code * 8 + static_cast<uint>(cur().unicode() - '0');
                        ++m_i;
                    }
                    out += QChar(static_cast<char16_t>(code));
                } else {
                    out += QLatin1Char('\\');
                    out += e; // an escape Python doesn't know stays as it was written
                }
            }
        }
    }
};

} // namespace

std::optional<QJsonValue> parse(const QString &text) {
    const QString stripped = strip(text).trimmed();
    return Reader(stripped).all();
}

} // namespace gvariant
