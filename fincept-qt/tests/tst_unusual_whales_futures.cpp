#include "screens/fno/UnusualWhalesFutures.h"

#include <QJsonArray>
#include <QTest>
#include <QUrlQuery>

using namespace fincept::screens::fno::uwfutures;

class TestUnusualWhalesFutures : public QObject {
    Q_OBJECT
  private slots:
    void contracts_only_match_the_selected_index_future() {
        auto row = [](QString name, QString product, QString expiry, bool spread = false, QString unit = "IPNT") {
            return QJsonObject{{"name", name},
                               {"product", product},
                               {"expiry", expiry},
                               {"is_spread", spread},
                               {"unit_of_measure", unit}};
        };
        const QJsonArray raw{row("ESZ6", "ES", "2026-12-18"),
                             row("ESZ6", "ES", "2026-12-18"),
                             row("ESU6", "ES", "2026-09-18"),
                             row("NQZ6", "NQ", "2026-12-18"),
                             row("ESZ6-ESH7", "ES", "2026-12-18", true),
                             row("MESZ6", "MES", "2026-12-18"),
                             row("ESH7", "ES", "2026-03-20"),
                             row("ESZ7", "ES", "2027-12-17", false, "BBL")};
        const auto result = parse_contracts({{"data", raw}}, "ES", QDate(2026, 12, 2));
        QVERIFY(result.is_ok());
        QCOMPARE(result.value().size(), 1);
        QCOMPARE(result.value().first().symbol, "ESZ6");
        QCOMPARE(result.value().first().expiry, QDate(2026, 12, 18));
        QVERIFY(parse_contracts({}, "ES", QDate(2026, 12, 2)).is_err());
    }

    void request_paths_cannot_cross_instruments_or_origin() {
        const auto contracts = contracts_url("NQ");
        QCOMPARE(contracts.host(), "api.unusualwhales.com");
        QCOMPARE(QUrlQuery(contracts).queryItemValue("q"), "NQ");
        const auto candles = candles_url("ES", "ESZ6");
        QCOMPARE(candles.path(), "/api/futures/ESZ6/candles");
        QCOMPARE(QUrlQuery(candles).queryItemValue("interval"), "5m");
        QVERIFY(candles_url("ES", "NQZ6").isEmpty());
        QVERIFY(candles_url("ES", "ESZ6/../trades").isEmpty());
        QVERIFY(candles_url("ES", "ES=F").isEmpty());
        QVERIFY(contracts_url("QQQ").isEmpty());
    }

    void candle_session_and_prices() {
        auto candle = [](QString start, QString end, QString date, QString close = "5990.25") {
            return QJsonObject{{"start", start}, {"end", end},  {"date", date},  {"o", "5989"},
                               {"c", close},     {"h", "5992"}, {"l", "5987.50"}};
        };
        const QDate date(2026, 12, 2);
        auto first = candle("2026-12-02T14:30:00Z", "2026-12-02T14:35:00Z", "2026-12-02");
        const auto next = candle("2026-12-02T09:35:00-05:00", "2026-12-02T09:39:59.999-05:00", "2026-12-02");
        const auto after_hours = candle("2026-12-02T23:00:00Z", "2026-12-02T23:05:00Z", "2026-12-03");
        const auto previous = candle("2026-12-01T15:00:00Z", "2026-12-01T15:05:00Z", "2026-12-01");
        const auto bars = parse_candles({{"data", QJsonArray{next, previous, first, first, after_hours}}}, date);
        QVERIFY(bars.is_ok());
        QCOMPARE(bars.value().size(), 2);
        QVERIFY(bars.value().first().timestamp < bars.value().last().timestamp);
        QCOMPARE(bars.value().first().close, 5990.25);
        first["c"] = "10000";
        QVERIFY(parse_candles({{"data", QJsonArray{first}}}, date).is_err());
        first = next;
        first["c"] = "5991";
        QVERIFY(parse_candles({{"data", QJsonArray{next, first}}}, date).is_err());
        first["start"] = "2026-12-02T14:30:00";
        QVERIFY(parse_candles({{"data", QJsonArray{first}}}, date).is_err());
        first["start"] = "2026-12-02T14:35:00Z";
        first["end"] = "2026-12-02T14:36:00Z";
        QVERIFY(parse_candles({{"data", QJsonArray{first}}}, date).is_err());
    }
};

QTEST_GUILESS_MAIN(TestUnusualWhalesFutures)
#include "tst_unusual_whales_futures.moc"
