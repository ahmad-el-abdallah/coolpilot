#include "displays/displaylayout.h"

#include <QRegularExpression>

#include <algorithm>
#include <cmath>
#include <limits>

namespace displayLayout {

namespace {

const double STEPS[] = {1.0, 1.25, 1.5, 1.75, 2.0, 2.25, 2.5, 3.0, 3.5, 4.0};   // what Windows offers

// Python's round(): halves go to the even number
int roundHalfEven(double x) { return static_cast<int>(std::nearbyint(x)); }

// "How much two boxes share along x and along y; negative = the hole between them"
QPair<int, int> overlap(const Box &a, const Box &b) {
    return {std::min(a[0] + a[2], b[0] + b[2]) - std::max(a[0], b[0]), std::min(a[1] + a[3], b[1] + b[3]) - std::max(a[1], b[1])};
}

// How much of an edge has to touch for the mouse to find the way across
int shared(int a, int b) { return std::max(1, std::min(a, b) / 8); }

bool collide(const Box &a, const Box &b) {
    const auto o = overlap(a, b);
    return o.first > 0 && o.second > 0;
}

bool touch(const Box &a, const Box &b) {
    const auto o = overlap(a, b);
    return (o.first == 0 && o.second >= shared(a[3], b[3])) || (o.second == 0 && o.first >= shared(a[2], b[2]));
}

int clampInt(int v, int lo, int hi) { return std::max(lo, std::min(v, hi)); }

// The four places next to `other`, each as close as possible to where `box` is now
QList<QPair<int, int>> beside(const Box &box, const Box &other) {
    const int x = box[0], y = box[1], w = box[2], h = box[3];
    const int ox = other[0], oy = other[1], ow = other[2], oh = other[3];
    const int my = shared(h, oh), mx = shared(w, ow);
    const int yy = clampInt(y, oy - h + my, oy + oh - my), xx = clampInt(x, ox - w + mx, ox + ow - mx);
    return {{ox + ow, yy}, {ox - w, yy}, {xx, oy + oh}, {xx, oy - h}};
}

bool isShowing(const Item &m) { return m.enabled && m.mirrorOf.isEmpty(); }

}  // namespace

bool isInternal(const QString &name) {
    static const QRegularExpression re(QStringLiteral("^(eDP|LVDS|DSI)"), QRegularExpression::CaseInsensitiveOption);
    return re.match(name).hasMatch();
}

Mode parseMode(const QString &mode) {
    static const QRegularExpression re(QStringLiteral("^(\\d+)x(\\d+)@([\\d.]+)(?:Hz)?$"));
    const auto m = re.match(mode);
    bool okW = false, okH = false, okR = false;
    Mode out;
    if (m.hasMatch()) {
        out.width = static_cast<int>(m.captured(1).toLongLong(&okW));
        out.height = static_cast<int>(m.captured(2).toLongLong(&okH));
        out.rate = m.captured(3).toDouble(&okR);
    }
    if (!m.hasMatch() || !okW || !okH || !okR) throw LayoutError{QStringLiteral("invalid mode '%1'").arg(mode)};
    return out;
}

std::optional<QString> closestMode(const QStringList &modes, int width, int height, std::optional<double> rate) {
    std::optional<QPair<double, QString>> best;
    for (const QString &m : modes) {
        const Mode p = parseMode(m);
        if (p.width != width || p.height != height) continue;
        const QPair<double, QString> candidate{std::fabs(p.rate - rate.value_or(0.0)), m};
        if (!best || candidate.first < best->first || (candidate.first == best->first && candidate.second < best->second)) best = candidate;
    }
    return best ? std::optional<QString>(best->second) : std::nullopt;
}

std::optional<double> cleanScale(int width, int height, double wanted) {
    int best = 0;
    double bestDistance = std::numeric_limits<double>::infinity();
    for (int k = 60; k <= 600; ++k) {
        if ((static_cast<long long>(width) * 120) % k != 0 || (static_cast<long long>(height) * 120) % k != 0) continue;
        const double d = std::fabs(k / 120.0 - wanted);
        if (d < bestDistance) {   // the first of equals
            bestDistance = d;
            best = k;
        }
    }
    if (best && std::fabs(best / 120.0 - wanted) <= 0.13) return best / 120.0;
    return std::nullopt;
}

QList<double> scales(int width, int height) {
    QList<double> out;
    for (const double step : STEPS) {
        const auto s = cleanScale(width, height, step);
        if (s && *s != 0.0 && !out.contains(*s) && (*s == 1.0 || std::min(width, height) / *s >= 480)) out.append(*s);
    }
    return out.isEmpty() ? QList<double>{1.0} : out;
}

QPair<int, int> logicalSize(const Item &item, bool scaled) {
    const Mode m = parseMode(item.mode);
    int w = m.width, h = m.height;
    if (item.transform % 2 != 0) std::swap(w, h);
    const double s = item.scale != 0.0 ? item.scale : 1.0;
    return scaled ? QPair<int, int>{roundHalfEven(w / s), roundHalfEven(h / s)} : QPair<int, int>{w, h};
}

Boxes settle(const Boxes &boxes, const QString &anchor) {
    Boxes placed;
    Boxes rest;
    for (const auto &b : boxes) (b.first == anchor ? placed : rest).append(b);
    if (placed.isEmpty()) throw LayoutError{QStringLiteral("'%1'").arg(anchor)};   // Python: KeyError
    auto fits = [&](const Box &b) {
        bool touching = false;
        for (const auto &p : placed) {
            if (collide(b, p.second)) return false;
            if (touch(b, p.second)) touching = true;
        }
        return touching;
    };
    auto distance = [&](const Box &b) {
        int best = std::numeric_limits<int>::max();
        for (const auto &p : placed) {
            const auto o = overlap(b, p.second);
            best = std::min(best, std::max(0, -o.first) + std::max(0, -o.second));
        }
        return best;
    };
    while (!rest.isEmpty()) {
        int pick = -1;
        for (int i = 0; i < rest.size() && pick < 0; ++i)
            if (fits(rest[i].second)) pick = i;
        if (pick < 0) {
            int bestDistance = std::numeric_limits<int>::max();
            for (int i = 0; i < rest.size(); ++i) {
                const int d = distance(rest[i].second);
                if (d < bestDistance) {   // the first of equals
                    bestDistance = d;
                    pick = i;
                }
            }
        }
        const QString name = rest[pick].first;
        Box box = rest[pick].second;
        rest.removeAt(pick);
        if (!fits(box)) {
            const Box *onTop = nullptr;
            for (const auto &p : placed) {
                const auto o = overlap(box, p.second);
                if (collide(box, p.second) && 2 * o.first * o.second > box[2] * box[3]) {
                    onTop = &p.second;
                    break;
                }
            }
            if (onTop) {   // e.g. it was a mirror until now: to the right, not wherever is nearest
                box[0] = (*onTop)[0] + (*onTop)[2];
                box[1] = (*onTop)[1];
            }
            QList<QPair<int, int>> spots;
            for (const auto &p : placed)
                for (const auto &s : beside(box, p.second)) {
                    bool free = true;
                    for (const auto &q : placed)
                        if (collide({s.first, s.second, box[2], box[3]}, q.second)) free = false;
                    if (free) spots.append(s);
                }
            if (!fits(box)) {
                if (spots.isEmpty()) throw LayoutError{QStringLiteral("min() iterable argument is empty")};
                long long bestDistance = std::numeric_limits<long long>::max();
                QPair<int, int> bestSpot = spots.first();
                for (const auto &s : spots) {
                    const long long dx = s.first - box[0], dy = s.second - box[1];
                    const long long d = dx * dx + dy * dy;
                    if (d < bestDistance) {
                        bestDistance = d;
                        bestSpot = s;
                    }
                }
                box[0] = bestSpot.first;
                box[1] = bestSpot.second;
            }
        }
        placed.append({name, box});
    }
    int left = std::numeric_limits<int>::max(), top = std::numeric_limits<int>::max();
    for (const auto &p : placed) {
        left = std::min(left, p.second[0]);
        top = std::min(top, p.second[1]);
    }
    Boxes out;
    for (const auto &p : placed) out.append({p.first, {p.second[0] - left, p.second[1] - top, p.second[2], p.second[3]}});
    return out;
}

Layout tidy(const Layout &input, bool scaled) {
    Layout layout = input;
    QStringList names, showing;
    for (const Item &m : layout) {
        names.append(m.name);
        if (isShowing(m)) showing.append(m.name);
    }
    if (showing.isEmpty()) throw LayoutError{QStringLiteral("at least one display has to stay on")};
    for (const Item &m : layout)
        if (!m.mirrorOf.isEmpty() && (!names.contains(m.mirrorOf) || !showing.contains(m.mirrorOf)))
            throw LayoutError{QStringLiteral("%1 can't duplicate %2: that display isn't showing anything itself").arg(m.name, m.mirrorOf)};
    QString main;
    for (const Item &m : layout)
        if (m.primary && showing.contains(m.name)) {
            main = m.name;
            break;
        }
    if (main.isEmpty()) {
        // min over (not internal, name)
        for (const QString &n : showing)
            if (main.isEmpty() || (isInternal(n) ? 0 : 1) < (isInternal(main) ? 0 : 1) || ((isInternal(n) ? 0 : 1) == (isInternal(main) ? 0 : 1) && n < main)) main = n;
    }
    Boxes boxes;
    for (const Item &m : layout)
        if (showing.contains(m.name)) {
            const auto size = logicalSize(m, scaled);
            boxes.append({m.name, {m.x, m.y, size.first, size.second}});
        }
    const Boxes placed = settle(boxes, main);
    auto boxOf = [&](const QString &name) -> const Box * {
        for (const auto &p : placed)
            if (p.first == name) return &p.second;
        return nullptr;
    };
    for (Item &m : layout) {
        m.primary = m.name == main;
        if (const Box *b = boxOf(m.mirrorOf.isEmpty() ? m.name : m.mirrorOf)) {
            m.x = (*b)[0];
            m.y = (*b)[1];
        }
    }
    std::stable_sort(layout.begin(), layout.end(), [](const Item &a, const Item &b) {
        const auto ka = std::make_tuple(!a.primary, !a.mirrorOf.isEmpty(), a.x), kb = std::make_tuple(!b.primary, !b.mirrorOf.isEmpty(), b.x);
        if (ka != kb) return ka < kb;
        return a.name < b.name;
    });
    return layout;
}

Layout project(const Layout &input, const QString &mode, const std::optional<QString> &name) {
    Layout layout = input;
    if (mode == QLatin1String("extend")) {
        for (Item &m : layout) {
            m.enabled = true;
            m.mirrorOf.clear();
        }
        return layout;
    }
    if (mode == QLatin1String("duplicate")) {
        if (layout.size() < 2) throw LayoutError{QStringLiteral("there is only one display connected")};
        QString source = layout.first().name;
        for (const Item &m : layout)
            if (m.primary && isShowing(m)) {
                source = m.name;
                break;
            }
        for (Item &m : layout) {
            m.enabled = true;
            m.mirrorOf = m.name == source ? QString() : source;
        }
        return layout;
    }
    if (mode == QLatin1String("only")) {
        bool known = false;
        for (const Item &m : layout) known = known || (name && m.name == *name);
        if (!known) throw LayoutError{QStringLiteral("unknown display '%1'").arg(name ? *name : QStringLiteral("None"))};
        for (Item &m : layout) {
            m.enabled = m.name == *name;
            m.mirrorOf.clear();
            m.primary = m.name == *name;
        }
        return layout;
    }
    throw LayoutError{QStringLiteral("unknown mode '%1'").arg(mode)};
}

Layout withCommonModes(const Layout &input, const QList<QPair<QString, QStringList>> &modes) {
    Layout layout = input;
    auto offered = [&](const QString &name) {
        for (const auto &p : modes)
            if (p.first == name) return p.second;
        throw LayoutError{QStringLiteral("'%1'").arg(name)};   // Python: KeyError
    };
    // the sources are the ones that show something of their own, as the layout was when we started
    QList<int> sources;
    for (int i = 0; i < layout.size(); ++i)
        if (isShowing(layout[i])) sources.append(i);
    for (const int si : sources) {
        QList<int> group{si};
        for (int i = 0; i < layout.size(); ++i)
            if (layout[i].mirrorOf == layout[si].name) group.append(i);
        if (group.size() == 1) continue;
        QList<QPair<int, int>> common;   // sizes that every one of the group offers (kept in the first one's order)
        bool first = true;
        for (const int gi : group) {
            QList<QPair<int, int>> sizes;
            for (const QString &x : offered(layout[gi].name)) {
                const Mode p = parseMode(x);
                if (!sizes.contains({p.width, p.height})) sizes.append({p.width, p.height});
            }
            if (first) {
                common = sizes;
                first = false;
            } else {
                QList<QPair<int, int>> keep;
                for (const auto &s : common)
                    if (sizes.contains(s)) keep.append(s);
                common = keep;
            }
        }
        if (common.isEmpty()) throw LayoutError{QStringLiteral("these displays have no resolution in common, so they can't show the same picture")};
        const Mode current = parseMode(layout[si].mode);
        QPair<int, int> chosen{current.width, current.height};
        if (!common.contains(chosen)) {
            chosen = common.first();
            for (const auto &s : common)
                if (static_cast<long long>(s.first) * s.second > static_cast<long long>(chosen.first) * chosen.second) chosen = s;
        }
        const double scale = layout[si].scale;
        const int transform = layout[si].transform;
        for (const int gi : group) {
            Item &m = layout[gi];
            const Mode have = parseMode(m.mode);
            if (have.width != chosen.first || have.height != chosen.second) {
                std::optional<QString> best;
                double bestRate = 0;
                for (const QString &x : offered(m.name)) {
                    const Mode p = parseMode(x);
                    if (p.width != chosen.first || p.height != chosen.second) continue;
                    if (!best || p.rate > bestRate) {   // the first of equals
                        best = x;
                        bestRate = p.rate;
                    }
                }
                if (!best) throw LayoutError{QStringLiteral("max() iterable argument is empty")};
                m.mode = *best;
            }
            m.scale = scale;
            m.transform = transform;
        }
    }
    return layout;
}

}  // namespace displayLayout
