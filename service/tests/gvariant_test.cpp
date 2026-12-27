// gvariant::parse equals Python's gnome_displays.parse on every case of tests/golden/gvariant.json (frozen when the
// Python version was removed)
#include "displays/gvariant.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtTest>

class GvariantTest : public QObject {
    Q_OBJECT
private slots:
    void golden() {
        QFile f(qEnvironmentVariableIsSet("GVARIANT_GOLDEN")
                    ? qEnvironmentVariable("GVARIANT_GOLDEN")
                    : QStringLiteral(GVARIANT_GOLDEN)); // another file for a one-off hunt
        QVERIFY2(f.open(QIODevice::ReadOnly), "the golden file is missing");
        const QJsonArray cases = QJsonDocument::fromJson(f.readAll()).array();
        QVERIFY(cases.size() > 500);
        int failures = 0;
        for (const QJsonValue &cv : cases) {
            const QJsonObject c = cv.toObject();
            const auto got = gvariant::parse(c["text"].toString());
            const bool ok = c["ok"].toBool();
            bool same = got.has_value() == ok;
            if (same && ok)
                same = QJsonDocument(QJsonArray{*got}).toJson() == QJsonDocument(QJsonArray{c["value"]}).toJson();
            if (!same && ++failures <= 15)
                qWarning().noquote()
                    << "DIFFERENT:" << QJsonDocument(QJsonArray{c["text"]}).toJson(QJsonDocument::Compact) << "python:"
                    << (ok ? QString::fromUtf8(QJsonDocument(QJsonArray{c["value"]}).toJson(QJsonDocument::Compact))
                           : QStringLiteral("refused"))
                    << "c++:"
                    << (got ? QString::fromUtf8(QJsonDocument(QJsonArray{*got}).toJson(QJsonDocument::Compact))
                            : QStringLiteral("refused"));
        }
        QCOMPARE(failures, 0);
    }
};

QTEST_APPLESS_MAIN(GvariantTest)
#include "gvariant_test.moc"
