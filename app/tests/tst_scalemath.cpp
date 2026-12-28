#include <QtTest>

#include "ScaleMath.h"

class ScaleMathTest : public QObject
{
    Q_OBJECT

private slots:
    void defaultsOnHundred();
    void scalingToOtherMaximums();
    void clamping();
    void roundTrip();
    void legacyMigration();
};

void ScaleMathTest::defaultsOnHundred()
{
    QCOMPARE(ScaleMath::valueFromPercent(0, 100), 0);
    QCOMPARE(ScaleMath::valueFromPercent(50, 100), 50);
    QCOMPARE(ScaleMath::valueFromPercent(99, 100), 99);
    QCOMPARE(ScaleMath::valueFromPercent(100, 100), 100);
}

void ScaleMathTest::scalingToOtherMaximums()
{
    QCOMPARE(ScaleMath::valueFromPercent(50, 255), 128);
    QCOMPARE(ScaleMath::valueFromPercent(100, 255), 255);
    QCOMPARE(ScaleMath::valueFromPercent(99, 255), 252);
    QCOMPARE(ScaleMath::valueFromPercent(33, 255), 84);
    QCOMPARE(ScaleMath::valueFromPercent(50, 65535), 32768);
    QCOMPARE(ScaleMath::valueFromPercent(100, 65535), 65535);
}

void ScaleMathTest::clamping()
{
    QCOMPARE(ScaleMath::valueFromPercent(-10, 100), 0);
    QCOMPARE(ScaleMath::valueFromPercent(150, 100), 100);
    QCOMPARE(ScaleMath::valueFromPercent(50, 0), 0);
    QVERIFY(qFuzzyIsNull(ScaleMath::percentFromValue(-5, 100)));
    QVERIFY(qFuzzyCompare(ScaleMath::percentFromValue(150, 100), 100.0));
    QVERIFY(qFuzzyIsNull(ScaleMath::percentFromValue(50, 0)));
}

void ScaleMathTest::roundTrip()
{
    const quint32 maximums[] = {100, 255, 1023, 65535};
    for (quint32 maximum : maximums) {
        const int values[] = {0, 1, static_cast<int>(maximum / 3), static_cast<int>(maximum / 2),
                              static_cast<int>(maximum) - 1, static_cast<int>(maximum)};
        for (int value : values) {
            const double percent = ScaleMath::percentFromValue(value, maximum);
            QCOMPARE(ScaleMath::valueFromPercent(percent, maximum), value);
        }
    }

    QVERIFY(qAbs(ScaleMath::percentFromValue(128, 255) - 12800.0 / 255.0) < 1e-9);
}

void ScaleMathTest::legacyMigration()
{
    QVERIFY(qFuzzyCompare(ScaleMath::legacyAbsoluteToPercent(50, 100), 50.0));
    QVERIFY(qFuzzyCompare(ScaleMath::legacyAbsoluteToPercent(50, 255), 50.0));
    QVERIFY(qFuzzyCompare(ScaleMath::legacyAbsoluteToPercent(100, 100), 100.0));
    QVERIFY(qFuzzyCompare(ScaleMath::legacyAbsoluteToPercent(200, 100), 100.0));
    QVERIFY(qFuzzyCompare(ScaleMath::legacyAbsoluteToPercent(300, 255), 100.0));
    QVERIFY(qFuzzyCompare(ScaleMath::legacyAbsoluteToPercent(-5, 100), 0.0));
    QVERIFY(qFuzzyIsNull(ScaleMath::legacyAbsoluteToPercent(150, 0)));
    QVERIFY(qAbs(ScaleMath::legacyAbsoluteToPercent(200, 255) - 20000.0 / 255.0) < 1e-9);
}

QTEST_APPLESS_MAIN(ScaleMathTest)

#include "tst_scalemath.moc"
