#include "services/quant_data/QuantDataFlow.h"

#include <QJsonDocument>
#include <QSet>
#include <QUrlQuery>
#include <QtTest>

using namespace fincept::quantdata;

class TestQuantDataFlow : public QObject {
    Q_OBJECT

  private slots:
    void request_filters_and_paging() {
        const FlowQuery query{QDate(2026, 5, 15), QStringLiteral("aapl"), 142500.50, true};
        const auto url = flow_endpoint(query);
        QCOMPARE(url.host(), QString("api.unusualwhales.com"));
        QCOMPARE(url.path(), QString("/api/option-trades/flow-alerts"));
        const QUrlQuery params(url);
        QCOMPARE(params.queryItemValue("ticker_symbol"), QString("AAPL"));
        QCOMPARE(params.queryItemValue("min_premium"), QString("142500"));
        QCOMPARE(params.queryItemValue("min_dte"), QString("0"));
        QCOMPARE(params.queryItemValue("max_dte"), QString("2"));
        QCOMPARE(params.queryItemValue("newer_than"), QString("2026-05-15T03:59:59.999999Z"));
        QCOMPARE(params.queryItemValue("older_than"), QString("2026-05-16T04:00:00.000000Z"));
        QCOMPARE(params.queryItemValue("limit"), QString("50"));
        QVERIFY(!params.hasQueryItem("is_sweep"));
        auto sweeps = query;
        sweeps.sweep_only = true;
        QCOMPARE(QUrlQuery(flow_endpoint(sweeps)).queryItemValue("is_sweep"), QString("true"));
        QVERIFY(!flow_endpoint(query, QJsonArray{"bad"}).isValid());
        QVERIFY(!flow_endpoint(query, QJsonArray{"10"}).isValid());
        QVERIFY(!validate_query({query.session_date, "-AAPL", 0, false}).isEmpty());
        QCOMPARE(QUrlQuery(flow_endpoint({QDate(2025, 3, 9), {}, 0, false})).queryItemValue("newer_than"),
                 QString("2025-03-09T04:59:59.999999Z"));
        QCOMPARE(QUrlQuery(flow_endpoint({QDate(2025, 3, 9), {}, 0, false})).queryItemValue("older_than"),
                 QString("2025-03-10T04:00:00.000000Z"));
    }

    void provider_fields_and_nulls() {
        const FlowQuery query{QDate(2023, 12, 12), "msft", 100, true};
        const auto alert = QJsonDocument::fromJson(R"({
            "alert_rule":"RepeatedHits","created_at":"2023-12-12 16:35:52.168490+00:00","expiry":"2023-12-15",
            "has_sweep":true,"has_floor":false,"all_opening_trades":null,"open_interest":7913,"option_chain":"MSFT231215C00375000","price":"4.05","strike":"375","ticker":"MSFT",
            "total_ask_side_prem":"151875","total_bid_side_prem":"405","total_premium":"186705",
            "total_size":461,"trade_count":32,"type":"call","underlying_price":null,"volume":2442
        })")
                               .object();
        auto other_symbol = alert, other_date = alert, other_expiry = alert, below_premium = alert;
        other_symbol["ticker"] = "AAPL";
        other_date["created_at"] = "2023-12-13T16:35:52.168490Z";
        other_expiry["expiry"] = "2023-12-22";
        below_premium["total_premium"] = "99.99";
        const auto page =
            parse_page({{"data", QJsonArray{alert, other_symbol, other_date, other_expiry, below_premium}}}, query);
        QVERIFY2(page.error.isEmpty(), qPrintable(page.error));
        QCOMPARE(page.trades.size(), 1);
        const auto& row = page.trades.first();
        QCOMPARE(row.alert_rule, QString("RepeatedHits"));
        QCOMPARE(row.ticker, QString("MSFT"));
        QCOMPARE(row.contract_type, QString("CALL"));
        QVERIFY(row.id.isEmpty() && !row.dedupe_key.isEmpty());
        QVERIFY(!row.stock_price && row.strike == 375. && row.option_price == 4.05);
        QVERIFY(row.premium == 186705. && row.ask_premium == 151875. && row.bid_premium == 405.);
        QVERIFY(row.size == 461 && row.trade_count == 32 && row.volume == 2442 && row.open_interest == 7913);
        QVERIFY(row.has_sweep == true && row.has_floor == false && !row.has_multileg && !row.all_opening);
        auto missing = alert, no = alert;
        missing.remove("has_sweep");
        no["has_sweep"] = false;
        auto only_sweeps = query;
        only_sweeps.sweep_only = true;
        QCOMPARE(parse_page({{"data", QJsonArray{missing, no, alert}}}, only_sweeps).trades.size(), 1);
        const auto examples = sample_page({query.session_date, {}, 0, false, true});
        QVERIFY(!examples.trades.isEmpty());
        for (const auto& sample : examples.trades)
            QVERIFY(sample.has_sweep == true);
        QCOMPARE(row.trade_time.time(), QTime(11, 35, 52, 168));
        QVERIFY(page.next_cursor.isEmpty());
        auto with_id = alert;
        with_id["id"] = "real-id";
        QCOMPARE(parse_page({{"data", QJsonArray{with_id}}}, query).trades.first().dedupe_key, QString("real-id"));
    }

    void continuation_overlap_and_invalid_responses() {
        const FlowQuery query{QDate(2023, 12, 12), {}, 0, false};
        QJsonObject row{{"ticker", "SPY"}, {"created_at", "2023-12-12T16:35:52.168490Z"}};
        QJsonArray rows;
        for (int i = 0; i < 50; ++i)
            rows.append(row);
        const auto first = parse_page({{"data", rows}}, query);
        QVERIFY(!first.next_cursor.isEmpty());
        const auto next = QUrlQuery(flow_endpoint(query, first.next_cursor));
        QCOMPARE(next.queryItemValue("limit"), QString("500"));
        QCOMPARE(next.queryItemValue("older_than"), QString("2023-12-12T16:35:52.168491Z"));
        while (rows.size() < 500)
            rows.append(row);
        auto saturated = parse_page({{"data", rows}}, query, first.next_cursor);
        QVERIFY(saturated.next_cursor.isEmpty() && !saturated.paging_note.isEmpty());
        row["created_at"] = "2023-12-12T16:35:52.168488Z";
        rows[499] = row;
        auto advanced = parse_page({{"data", rows}}, query, first.next_cursor);
        QVERIFY(!advanced.next_cursor.isEmpty() && advanced.paging_note.isEmpty());
        QVERIFY(advanced.next_cursor != first.next_cursor);
        QVERIFY(!parse_page({}, query).error.isEmpty());
        QVERIFY(!parse_page({{"data", QJsonArray{row, 42}}}, query).error.isEmpty());
        row["created_at"] = "2023-12-12T16:35:52";
        QVERIFY(!parse_page({{"data", QJsonArray{row}}}, query).error.isEmpty());
        QVERIFY(parse_page({{"data", QJsonArray{}}}, query).trades.isEmpty());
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
