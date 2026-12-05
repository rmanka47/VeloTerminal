#include "screens/fno/FnoStudyChart.h"

#include <QComboBox>
#include <QDialog>
#include <QListWidget>
#include <QLocale>
#include <QPushButton>
#include <QSpinBox>
#include <QtTest>

using fincept::screens::fno::FnoStudyChart;
using fincept::services::HistoryPoint;

namespace {
QVector<HistoryPoint> rising_bars(double start, int count) {
    QVector<HistoryPoint> bars;
    for (int i = 0; i < count; ++i) {
        HistoryPoint bar{};
        bar.timestamp = 1781098200 + i * 300;
        bar.open = bar.close = start + i;
        bar.high = bar.close + 1;
        bar.low = bar.close - 1;
        bars.append(bar);
    }
    return bars;
}
} // namespace

class TestFnoStudyChart : public QObject {
    Q_OBJECT

  private slots:
    void local_studies_follow_the_displayed_instrument() {
        QLocale::setDefault(QLocale::c());
        FnoStudyChart chart(true, nullptr);
        chart.set_series(rising_bars(100, 40), {{125000, 1700}}, 8.25, true);
        const int original_minimum = chart.minimumHeight();
        chart.edit_indicators();
        auto* dialog = chart.findChild<QDialog*>("fnoStudyDialog");
        QVERIFY(dialog);
        auto* kind = dialog->findChild<QComboBox*>("fnoStudyType");
        auto* period = dialog->findChild<QSpinBox*>("fnoStudyPeriod");
        auto* add = dialog->findChild<QPushButton*>("fnoStudyApply");
        auto* remove = dialog->findChild<QPushButton*>("fnoStudyRemove");
        auto* active = dialog->findChild<QListWidget*>("fnoActiveStudies");
        QVERIFY(kind && period && add && remove && active);
        const auto select = [&](const QString& id, int n = 0) {
            const auto row = kind->findData(id);
            QVERIFY(row >= 0);
            kind->setCurrentIndex(row);
            if (n)
                period->setValue(n);
            add->click();
        };

        select("SMA", 3);
        select("SMA", 3);
        QCOMPARE(active->count(), 1);
        select("EMA", 5);
        select("WMA", 5);
        select("HMA", 9);
        select("BB", 20);
        const int price_height = chart.minimumHeight();
        select("RSI", 14);
        QVERIFY(chart.minimumHeight() > price_height);
        const int percent_height = chart.minimumHeight();
        select("STOCH", 14);
        QCOMPARE(chart.minimumHeight(), percent_height);
        select("MACD");
        QVERIFY(chart.minimumHeight() > percent_height);
        QCOMPARE(active->count(), 8);
        const auto full = chart.accessibleDescription();
        QVERIFY(full.contains("chart level 133.25"));
        QVERIFY(full.contains("SMA (3) = 138.00"));
        QVERIFY(full.contains("EMA (5) = 137.00"));
        QVERIFY(full.contains("WMA (5) = 137.67"));
        QVERIFY(full.contains("RSI (14) = 100.00"));
        QVERIFY(full.contains("MACD (12, 26, 9) line = 7.00"));
        QVERIFY(full.contains("STOCH (14, 3, 3) %K = 93.33"));
        QVERIFY(!full.contains("needs more candles"));
        QVERIFY(!chart.grab().isNull());

        chart.set_series(rising_bars(1000, 3), {}, 0, false);
        auto switched = chart.accessibleDescription();
        QVERIFY(switched.contains("SMA (3) = 1001.00"));
        QVERIFY(switched.contains("RSI (14) = needs more candles"));
        QVERIFY(!switched.contains("chart level"));
        chart.set_series({}, {}, 0, false);
        QVERIFY(chart.accessibleDescription().contains("0 five-minute candles"));
        QVERIFY(chart.accessibleDescription().contains("SMA (3) = needs more candles"));

        while (active->count()) {
            active->setCurrentRow(0);
            remove->click();
        }
        QCOMPARE(chart.minimumHeight(), original_minimum);
        QVERIFY(!chart.accessibleDescription().contains("SMA"));
    }
};

QTEST_MAIN(TestFnoStudyChart)
#include "tst_fno_study_chart.moc"
