#include "services/quant_data/QuantDataFlow.h"

#include <QSet>
#include <QtTest>

using namespace fincept::quantdata;

class TestQuantDataFlow : public QObject {
    Q_OBJECT

  private slots:
    void request_filters_and_paging() {
        FlowQuery query;
        query.session_date = QDate(2026, 5, 15); // A Friday, so only three expiration dates remain in the week.
        query.ticker = "AAPL";
        query.min_premium = 142500;
        query.expiry_this_week = true;
        const QJsonArray cursor{"1747137612000", "print-007"};
        const auto body = request_body(query, cursor);
        QCOMPARE(body.value("sessionDate").toString(), QString("2026-05-15"));
        QCOMPARE(body.value("size").toInt(), 50);
        QCOMPARE(body.value("searchAfter").toArray(), cursor);
        const auto sort = body.value("sort").toObject();
        QCOMPARE(sort.value("field").toString(), QString("tradeTime"));
        QCOMPARE(sort.value("direction").toString(), QString("DESCENDING"));
        const auto filter = body.value("filter").toObject();
        QCOMPARE(filter.value("ticker").toString(), QString("AAPL"));
        QCOMPARE(filter.value("premiumRange").toObject().value("min").toDouble(), 142500.);
        const QJsonArray expirations{"2026-05-15", "2026-05-16", "2026-05-17"};
        QCOMPARE(filter.value("expirationDates").toArray(), expirations);
        QVERIFY(!request_body(query).contains("searchAfter"));
    }

    void provider_fields_and_nulls() {
        const QByteArray body = R"({
            "data":[{"id":"print-007","ticker":"AAPL","contractType":"CALL","expirationDate":"2026-05-16",
                     "strikePrice":220,"premium":142500,"size":500,"volume":500,"optionPrice":2.85,
                     "stockPrice":213.45,"tradeSideCode":"ABOVE_ASK","tradeConsolidationType":"SWEEP",
                     "isUnusual":true,"tradeTime":1747137612000},{"id":"partial","premium":null,"isUnusual":false}],
            "nextSearchAfter":["1747137612000","print-007"]
        })";
        const auto page = parse_page(body);
        QVERIFY2(page.error.isEmpty(), qPrintable(page.error));
        QCOMPARE(page.trades.size(), 2);
        const auto& trade = page.trades.first();
        QCOMPARE(trade.id, QString("print-007"));
        QCOMPARE(trade.ticker, QString("AAPL"));
        QCOMPARE(trade.contract_type, QString("CALL"));
        QCOMPARE(trade.side, QString("ABOVE_ASK"));
        QCOMPARE(trade.consolidation, QString("SWEEP"));
        QCOMPARE(trade.expiration, QDate(2026, 5, 16));
        QCOMPARE(trade.trade_time.toMSecsSinceEpoch(), qint64(1747137612000));
        QCOMPARE(trade.trade_time.offsetFromUtc(), -4 * 3600);
        QVERIFY(trade.strike == 220. && trade.premium == 142500. && trade.option_price == 2.85);
        QVERIFY(trade.size == 500 && trade.volume == 500 && trade.stock_price == 213.45);
        QVERIFY(trade.is_unusual == true);
        const auto& partial = page.trades.last();
        QVERIFY(!partial.trade_time.isValid() && !partial.expiration.isValid());
        QVERIFY(!partial.premium.has_value() && !partial.open_interest.has_value());
        QVERIFY(partial.is_unusual == false);
        const QJsonArray expected{"1747137612000", "print-007"};
        QCOMPARE(page.next_cursor, expected);
    }

    void terminal_and_malformed_pages() {
        for (const QByteArray& body :
             {QByteArray(R"({"data":[]})"), QByteArray(R"({"data":[],"nextSearchAfter":null})")}) {
            const auto page = parse_page(body);
            QVERIFY2(page.error.isEmpty(), qPrintable(page.error));
            QVERIFY(page.next_cursor.isEmpty() && page.trades.isEmpty());
        }
        for (const QByteArray body : {"not JSON", "[]", "{}", R"({"data":{}})", R"({"data":[{"id":"a"},42]})",
                                      R"({"data":[],"nextSearchAfter":"opaque"})"}) {
            const auto page = parse_page(body);
            QVERIFY2(!page.error.isEmpty(), body.constData());
        }
    }

    void sample_pagination_filters_and_weekends() {
        FlowQuery query;
        query.session_date = QDate(2026, 5, 13);
        const auto first = sample_page(query);
        QVERIFY2(first.error.isEmpty(), qPrintable(first.error));
        QVERIFY(!first.trades.isEmpty() && !first.next_cursor.isEmpty());
        const auto second = sample_page(query, first.next_cursor);
        QVERIFY2(second.error.isEmpty(), qPrintable(second.error));
        QVERIFY(!second.trades.isEmpty() && second.next_cursor.isEmpty());
        QSet<QString> ids;
        for (const auto* page : {&first, &second}) {
            for (const auto& trade : page->trades) {
                QVERIFY(!trade.id.isEmpty() && !ids.contains(trade.id));
                ids.insert(trade.id);
            }
        }

        const auto& example = first.trades.first();
        QVERIFY(example.premium.has_value());
        query.ticker = example.ticker;
        query.min_premium = *example.premium;
        const auto filtered = sample_page(query);
        QVERIFY2(filtered.error.isEmpty(), qPrintable(filtered.error));
        bool found_equal = false;
        for (const auto& trade : filtered.trades) {
            QCOMPARE(trade.ticker, query.ticker);
            QVERIFY(trade.premium && *trade.premium >= query.min_premium);
            found_equal |= trade.id == example.id;
        }
        QVERIFY(found_equal); // A print at the exact threshold still qualifies.

        query.ticker.clear();
        query.min_premium = 0;
        query.expiry_this_week = true;
        const auto weekly = sample_page(query);
        QVERIFY2(weekly.error.isEmpty(), qPrintable(weekly.error));
        QVERIFY(!weekly.trades.isEmpty());
        const QDate sunday(2026, 5, 17);
        for (const auto& trade : weekly.trades)
            QVERIFY(trade.expiration >= query.session_date && trade.expiration <= sunday);

        query = FlowQuery{};
        query.session_date = QDate(2026, 5, 16);
        const auto weekend = sample_page(query);
        QVERIFY2(weekend.error.isEmpty(), qPrintable(weekend.error));
        QVERIFY(weekend.trades.isEmpty() && weekend.next_cursor.isEmpty());
    }
};

QTEST_APPLESS_MAIN(TestQuantDataFlow)
#include "tst_quantdata_flow.moc"
