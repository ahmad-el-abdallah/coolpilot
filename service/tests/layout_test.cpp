// displayLayout equals Python's display_layout.py on every case of tests/golden/layout.json (frozen when the Python
// version was removed)
#include "displays/displaylayout.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtTest>

using namespace displayLayout;

namespace {

Item itemOf(const QJsonObject &o) {
    Item m;
    m.name = o["name"].toString();
    m.enabled = o["enabled"].toBool();
    m.x = o["x"].toInt();
    m.y = o["y"].toInt();
    m.mode = o["mode"].toString();
    m.scale = o["scale"].toDouble();
    m.transform = o["transform"].toInt();
    m.primary = o["primary"].toBool();
    m.mirrorOf = o["mirror_of"].isNull() ? QString() : o["mirror_of"].toString();
    return m;
}

QJsonObject objectOf(const Item &m) {
    return {{"name", m.name},
            {"enabled", m.enabled},
            {"x", m.x},
            {"y", m.y},
            {"mode", m.mode},
            {"scale", m.scale},
            {"transform", m.transform},
            {"primary", m.primary},
            {"mirror_of", m.mirrorOf.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(m.mirrorOf)}};
}

Layout layoutOf(const QJsonArray &a) {
    Layout l;
    for (const QJsonValue &v : a) l.append(itemOf(v.toObject()));
    return l;
}

QJsonArray arrayOf(const Layout &l) {
    QJsonArray a;
    for (const Item &m : l) a.append(objectOf(m));
    return a;
}

QJsonArray boxesJson(const Boxes &b) {
    QJsonArray a;
    for (const auto &p : b)
        a.append(QJsonArray{p.first, QJsonArray{p.second[0], p.second[1], p.second[2], p.second[3]}});
    return a;
}

Boxes boxesOf(const QJsonArray &a) {
    Boxes b;
    for (const QJsonValue &v : a) {
        const QJsonArray pair = v.toArray(), box = pair[1].toArray();
        b.append({pair[0].toString(), {box[0].toInt(), box[1].toInt(), box[2].toInt(), box[3].toInt()}});
    }
    return b;
}

// What the golden file says Python answered: {"value": ...} or {"error": text}. Our answer is made the same way, then
// compared as JSON.
template <typename F> QJsonObject answer(F f) {
    try {
        return {{"value", f()}};
    } catch (const LayoutError &e) {
        return {{"error", e.message}};
    }
}

} // namespace

class LayoutTest : public QObject {
    Q_OBJECT
    QJsonObject golden;

private slots:
    void initTestCase() {
        QFile f(QStringLiteral(LAYOUT_GOLDEN));
        QVERIFY2(f.open(QIODevice::ReadOnly), "the golden file is missing");
        golden = QJsonDocument::fromJson(f.readAll()).object();
        QVERIFY(!golden.isEmpty());
    }

    void parseMode() {
        for (const QJsonValue &c : golden["parse_mode"].toArray()) {
            const QJsonObject o = c.toObject();
            const QJsonObject got = answer([&]() -> QJsonValue {
                const Mode m = displayLayout::parseMode(o["in"].toString());
                return QJsonArray{m.width, m.height, m.rate};
            });
            QCOMPARE(got, o["out"].toObject());
        }
    }

    void closestMode() {
        for (const QJsonValue &c : golden["closest_mode"].toArray()) {
            const QJsonObject o = c.toObject();
            QStringList modes;
            for (const QJsonValue &m : o["modes"].toArray()) modes.append(m.toString());
            const QJsonObject got = answer([&]() -> QJsonValue {
                const auto r = displayLayout::closestMode(
                    modes, o["w"].toInt(), o["h"].toInt(),
                    o["rate"].isNull() ? std::nullopt : std::optional<double>(o["rate"].toDouble()));
                return r ? QJsonValue(*r) : QJsonValue(QJsonValue::Null);
            });
            QCOMPARE(got, o["out"].toObject());
        }
    }

    void cleanScale() {
        for (const QJsonValue &c : golden["clean_scale"].toArray()) {
            const QJsonObject o = c.toObject();
            const auto r = displayLayout::cleanScale(o["w"].toInt(), o["h"].toInt(), o["wanted"].toDouble());
            if (o["out"].isNull())
                QVERIFY2(!r, qPrintable(QJsonDocument(o).toJson(QJsonDocument::Compact)));
            else
                QVERIFY2(r && *r == o["out"].toDouble(), qPrintable(QJsonDocument(o).toJson(QJsonDocument::Compact)));
        }
    }

    void scales() {
        for (const QJsonValue &c : golden["scales"].toArray()) {
            const QJsonObject o = c.toObject();
            QJsonArray got;
            for (const double s : displayLayout::scales(o["w"].toInt(), o["h"].toInt())) got.append(s);
            QCOMPARE(got, o["out"].toArray());
        }
    }

    void logicalSize() {
        for (const QJsonValue &c : golden["logical_size"].toArray()) {
            const QJsonObject o = c.toObject();
            const auto s = displayLayout::logicalSize(itemOf({{"mode", o["item"].toObject()["mode"]},
                                                              {"scale", o["item"].toObject()["scale"]},
                                                              {"transform", o["item"].toObject()["transform"]}}),
                                                      o["scaled"].toBool());
            QCOMPARE((QJsonArray{s.first, s.second}), o["out"].toArray());
        }
    }

    void settle() {
        for (const QJsonValue &c : golden["settle"].toArray()) {
            const QJsonObject o = c.toObject();
            QCOMPARE(boxesJson(displayLayout::settle(boxesOf(o["boxes"].toArray()), o["anchor"].toString())),
                     o["out"].toArray());
        }
    }

    void tidy() {
        for (const QJsonValue &c : golden["tidy"].toArray()) {
            const QJsonObject o = c.toObject();
            const QJsonObject got = answer([&]() -> QJsonValue {
                return arrayOf(displayLayout::tidy(layoutOf(o["layout"].toArray()), o["scaled"].toBool()));
            });
            QVERIFY2(got == o["out"].toObject(),
                     qPrintable(QJsonDocument(o).toJson(QJsonDocument::Compact) +
                                "\ngot: " + QJsonDocument(got).toJson(QJsonDocument::Compact)));
        }
    }

    void project() {
        for (const QJsonValue &c : golden["project"].toArray()) {
            const QJsonObject o = c.toObject();
            const QJsonObject got = answer([&]() -> QJsonValue {
                return arrayOf(displayLayout::project(
                    layoutOf(o["layout"].toArray()), o["mode"].toString(),
                    o["name"].isNull() ? std::nullopt : std::optional<QString>(o["name"].toString())));
            });
            QVERIFY2(got == o["out"].toObject(),
                     qPrintable(QJsonDocument(o).toJson(QJsonDocument::Compact) +
                                "\ngot: " + QJsonDocument(got).toJson(QJsonDocument::Compact)));
        }
    }

    void withCommonModes() {
        for (const QJsonValue &c : golden["with_common_modes"].toArray()) {
            const QJsonObject o = c.toObject();
            QList<QPair<QString, QStringList>> modes;
            for (const QJsonValue &p : o["modes"].toArray()) {
                QStringList list;
                for (const QJsonValue &m : p.toArray()[1].toArray()) list.append(m.toString());
                modes.append({p.toArray()[0].toString(), list});
            }
            const QJsonObject got = answer([&]() -> QJsonValue {
                return arrayOf(displayLayout::withCommonModes(layoutOf(o["layout"].toArray()), modes));
            });
            QVERIFY2(got == o["out"].toObject(),
                     qPrintable(QJsonDocument(o).toJson(QJsonDocument::Compact) +
                                "\ngot: " + QJsonDocument(got).toJson(QJsonDocument::Compact)));
        }
    }
};

QTEST_APPLESS_MAIN(LayoutTest)
#include "layout_test.moc"
