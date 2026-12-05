#include "services/unusual_whales/ChartIndicatorData.h"

#include <QDateTime>
#include <QJsonArray>
#include <QSet>
#include <QTimeZone>
#include <QUrlQuery>
#include <QtTest>

#include <cmath>

using namespace fincept::uwindicators;
namespace {
const QTimeZone ny("America/New_York");
Query chart(const QString& function = QStringLiteral("SMA"), const QString& interval = QStringLiteral("daily")) {
    Query q;
    q.ticker = "SPY";
    q.function = function;
    q.interval = interval;
    q.session = QDateTime::currentDateTimeUtc().toTimeZone(ny).date();
    while (q.session.dayOfWeek() > 5)
        q.session = q.session.addDays(-1);
    return q;
}
QJsonObject payload(const QJsonArray& rows) {
    return {{"data", rows}};
}
QJsonObject row(const QString& date, const QJsonObject& values) {
    return {{"date", date}, {"values", values}};
}
qint64 day_ms(const QDate& d) {
    return d.startOfDay(QTimeZone::UTC).toMSecsSinceEpoch();
}
} // namespace

class ChartIndicatorsTest : public QObject {
    Q_OBJECT

  private slots:
    void registryAndRequests() {
        const QStringList published =
            QStringLiteral("SMA EMA WMA DEMA TEMA TRIMA KAMA MAMA T3 MACD MACDEXT STOCH STOCHF RSI STOCHRSI "
                           "WILLR ADX ADXR APO PPO MOM BOP CCI CMO ROC ROCR AROON AROONOSC MFI TRIX ULTOSC "
                           "DX MINUS_DI PLUS_DI MINUS_DM PLUS_DM BBANDS MIDPOINT MIDPRICE SAR TRANGE ATR NATR "
                           "AD ADOSC OBV HT_TRENDLINE HT_SINE HT_TRENDMODE HT_DCPERIOD HT_DCPHASE HT_PHASOR VWAP")
                .split(' ');
        QCOMPARE(registry().size(), published.size());
        QCOMPARE(intervals().size(), 8);
        QSet<QString> ids;
        for (const auto& study : registry()) {
            QVERIFY(published.contains(study.function) && !ids.contains(study.function));
            QVERIFY(!study.label.isEmpty() && !study.unit.isEmpty());
            ids.insert(study.function);
            const auto q = chart(study.function, "5min");
            const auto url = endpoint(q);
            QCOMPARE(url.host(), "api.unusualwhales.com");
            QCOMPARE(url.path(), "/api/stock/SPY/technical-indicator/" + study.function);
            QUrlQuery params(url);
            QCOMPARE(params.queryItemValue("month"), q.session.toString("yyyy-MM"));
            QCOMPARE(params.hasQueryItem("time_period"), study.uses_period);
            QCOMPARE(params.hasQueryItem("series_type"), study.uses_series);
        }
        auto q = chart("rsi");
        q.ticker = " brk.b ";
        q.period = 21;
        q.series = "open";
        auto url = endpoint(q);
        QCOMPARE(url.path(), "/api/stock/BRK.B/technical-indicator/RSI");
        QCOMPARE(QUrlQuery(url).queryItemValue("time_period"), "21");
        QCOMPARE(QUrlQuery(url).queryItemValue("series_type"), "open");
        QVERIFY(!QUrlQuery(url).hasQueryItem("month"));
        q.period = 0;
        QVERIFY(endpoint(q).isEmpty());
        q.function = "BOP";
        QCOMPARE(QUrlQuery(endpoint(q)).queryItems().size(), 1);
        q.function = "VWAP";
        QVERIFY(endpoint(q).isEmpty());
        q.interval = "1min";
        QVERIFY(!endpoint(q).isEmpty());
        q.month = "not-a-month";
        QVERIFY(endpoint(q).isEmpty());
        q.month = q.session.addMonths(-1).toString("yyyy-MM");
        QVERIFY(endpoint(q).isEmpty());
        q.month.clear();
        q.ticker = "../SPY";
        QVERIFY(endpoint(q).isEmpty() && price_endpoint(q).isEmpty());
    }

    void regularHoursAndBasicHistory() {
        const auto today = QDateTime::currentDateTimeUtc().toTimeZone(ny).date();
        const auto earliest = today.addYears(-2);
        for (const auto& interval : intervals()) {
            auto q = chart("SMA", interval);
            q.session = earliest.addDays(16);
            const auto url = price_endpoint(q);
            QVERIFY(url.isValid());
            const QUrlQuery params(url);
            QCOMPARE(params.queryItemValue("market_time[]"), "r");
            QCOMPARE(params.queryItemValue("limit"), "2500");
            if (is_intraday(interval)) {
                QCOMPARE(params.queryItemValue("date"), q.session.toString(Qt::ISODate));
                QVERIFY(!params.hasQueryItem("timeframe"));
            } else {
                QCOMPARE(params.queryItemValue("timeframe"), "16D");
                QCOMPARE(params.queryItemValue("end_date"), q.session.toString(Qt::ISODate));
            }
            q.session = earliest;
            QCOMPARE(QUrlQuery(price_endpoint(q)).queryItemValue("date"), earliest.toString(Qt::ISODate));
            q.session = earliest.addDays(-1);
            QVERIFY(price_endpoint(q).isEmpty() && endpoint(q).isEmpty());
        }
        auto q = chart("SMA", "monthly");
        QVERIFY(price_endpoint(q).path().endsWith("/ohlc/1d"));
        q.interval = "weekly";
        QVERIFY(price_endpoint(q).path().endsWith("/ohlc/1w"));
        q.interval = "60min";
        QVERIFY(price_endpoint(q).path().endsWith("/ohlc/1h"));
        q.session = {};
        q.month = today.addMonths(-1).toString("yyyy-MM");
        const QUrlQuery price(price_endpoint(q));
        const auto first = QDate::fromString(q.month + "-01", Qt::ISODate);
        QCOMPARE(price.queryItemValue("end_date"), first.addMonths(1).addDays(-1).toString(Qt::ISODate));
        QCOMPARE(price.queryItemValue("timeframe"), QString::number(first.daysInMonth() - 1) + "D");
    }

    void multiOutputAndGaps() {
        auto q = chart("MACD");
        q.session = QDate(2025, 7, 15);
        auto r = parse(
            q, payload({row("2025-07-15", {{"MACD", "1.5"}, {"MACD_Signal", 0.8}, {"MACD_Hist", "0.7"}}),
                        row("2025-07-11", {{"MACD", "-1.1"}, {"MACD_Hist", QJsonValue::Null}}),
                        row("2025-07-14", {{"MACD", 0}, {"MACD_Hist", "NaN"}}), row("2025-07-16", {{"MACD", 3}})}));
        QVERIFY2(r.error.isEmpty(), qPrintable(r.error));
        QCOMPARE(r.series.size(), 3);
        QCOMPARE(r.series[0].name, "MACD");
        QCOMPARE(r.series[0].points.size(), 3);
        QCOMPARE(r.series[0].points[0], QPointF(day_ms(QDate(2025, 7, 11)), -1.1));
        QCOMPARE(r.series[0].points[1].y(), 0.);
        QCOMPARE(r.series[1].name, "MACD_Hist");
        QVERIFY(std::isnan(r.series[1].points[1].y()));
        QCOMPARE(r.series[1].points[2].y(), .7);
        auto entry = row("2025-07-15", {{"MACD", 1}});
        auto wrong = entry;
        wrong["ticker"] = "QQQ";
        QVERIFY(!parse(q, payload({wrong})).error.isEmpty());
        QVERIFY(!parse(q, payload({entry, row("2025-07-15", {{"MACD", 2}})})).error.isEmpty());
        QVERIFY(parse(q, payload({entry, entry})).error.isEmpty());
        QVERIFY(!parse(q, {{"data", "invalid"}}).error.isEmpty());
        QVERIFY(!parse(q, payload({row("2025-07-15", {{"MACD", "infinity"}})})).error.isEmpty());
        q.function = "SMA";
        entry["time_period"] = 13;
        QVERIFY(!parse(q, payload({entry})).error.isEmpty());
    }

    void intradayTimestampAlignment() {
        for (const auto& date : {QDate(2025, 2, 10), QDate(2025, 7, 7)}) {
            auto q = chart("SMA", "5min");
            q.session = date;
            const auto dt = QDateTime(date, QTime(9, 30), ny);
            auto r = parse(q, payload({row(date.toString(Qt::ISODate) + " 09:30:00", {{"SMA", "595.125"}})}));
            const auto candle = QJsonObject{
                {"start_time", dt.toUTC().toString(Qt::ISODateWithMs)}, {"close", "596.25"}, {"market_time", "r"}};
            const auto previous =
                QJsonObject{{"start_time", dt.addDays(-1).toUTC().toString(Qt::ISODate)}, {"close", 500}};
            auto after = candle;
            after["market_time"] = "po";
            after["close"] = 0;
            auto price = parse_price(q, payload({previous, candle, after}));
            QVERIFY2(r.error.isEmpty(), qPrintable(r.error));
            QVERIFY2(price.error.isEmpty(), qPrintable(price.error));
            QCOMPARE(r.series.front().points[0].x(), double(dt.toMSecsSinceEpoch()));
            QCOMPARE(price.series.front().points.size(), 1);
            QCOMPARE(r.series.front().points[0].x(), price.series.front().points[0].x());
            QVERIFY(!parse(q, payload({row(date.toString(Qt::ISODate), {{"SMA", "595.125"}})})).error.isEmpty());
        }
    }

    void weeklyAndMonthlyClose() {
        auto q = chart("SMA", "weekly");
        q.session = QDate(2025, 7, 31);
        auto study = parse(q, payload({row("2025-07-25", {{"SMA", "600.12"}})}));
        auto candle = [](const char* d, double p) { return QJsonObject{{"date", d}, {"close", p}}; };
        auto price = parse_price(q, payload({candle("2025-07-21", 601)}));
        QVERIFY(study.error.isEmpty() && price.error.isEmpty());
        QCOMPARE(study.series.front().points.front().x(), price.series.front().points.front().x());
        q.interval = "monthly";
        price = parse_price(q, payload({candle("2025-07-31", 603), candle("2025-08-01", 604), candle("2025-06-30", 596),
                                        candle("2025-07-01", 598)}));
        QVERIFY2(price.error.isEmpty(), qPrintable(price.error));
        QCOMPARE(price.series.front().points, QVector<QPointF>({{double(day_ms(QDate(2025, 6, 1))), 596.},
                                                                {double(day_ms(QDate(2025, 7, 1))), 603.}}));
        QVERIFY(!parse_price(q, payload({candle("2025-07-31", 603), candle("2025-07-31", 600)})).error.isEmpty());
        QVERIFY(!parse_price(q, payload({QJsonObject{
                                    {"date", "2025-07-31"}, {"close", QJsonValue::Null}, {"missing_periscope", true}}}))
                     .error.isEmpty());
    }

    void reproducibleSamples() {
        auto q = chart("SMA", "5min");
        const auto price = sample_price(q);
        QVERIFY2(price.error.isEmpty(), qPrintable(price.error));
        const auto closes = price.series.front().points;
        QCOMPARE(closes.size(), 78);
        QCOMPARE(QDateTime::fromMSecsSinceEpoch(closes[77].x(), ny).time(), QTime(15, 55));
        for (const auto& f : registry()) {
            q.function = f.function;
            const auto result = sample(q);
            QVERIFY2(result.error.isEmpty(), qPrintable(f.function + ": " + result.error));
            QVERIFY(!result.series.isEmpty());
            for (const auto& line : result.series) {
                QVERIFY(!line.name.isEmpty());
                QCOMPARE(line.points.size(), closes.size());
                for (int i = 0; i < closes.size(); ++i) {
                    QCOMPARE(line.points[i].x(), closes[i].x());
                    QVERIFY(std::isfinite(line.points[i].y()));
                }
            }
        }
        q.function = "SMA";
        double expected = 0;
        for (int i = 0; i < 14; ++i)
            expected += closes[i].y();
        QVERIFY(std::abs(sample(q).series.front().points[13].y() - expected / 14) < .00002);
        q.ticker = "SPX";
        QVERIFY(std::abs(sample_price(q).series.front().points[10].y() - closes[10].y() * 10) < 1e-7);
        q.period = 20;
        QVERIFY(!sample(q).error.isEmpty());
        q.period = 14;
        q.ticker = "AAPL";
        QVERIFY(!sample(q).error.isEmpty() && !sample_price(q).error.isEmpty());
        q.ticker = "QQQ";
        q.interval = "monthly";
        QCOMPARE(sample(q).series.front().points.size(), 78);
        q.interval = "5min";
        q.session = QDate(2025, 7, 5);
        QVERIFY(!sample_price(q).error.isEmpty());
    }
};

QTEST_APPLESS_MAIN(ChartIndicatorsTest)
#include "tst_uw_chartindicators.moc"
