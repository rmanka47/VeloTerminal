#include "services/quant_data/QuantDataAnalytics.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QUrlQuery>
#include <QtTest>

using namespace fincept::quantdata;

namespace {
AnalyticsQuery query_for(const QString& ticker = "SPX") {
    return {ticker, QDate(2026, 5, 13), {}};
}

QJsonObject exposure(QString strike = "5980", QString call = "180", QString put = "-55",
                     QString time = "2026-05-13 16:59:00.481000+00:00", QString price = "5972.5") {
    return {{"strike", strike}, {"call_gamma_oi", call}, {"put_gamma_oi", put}, {"time", time}, {"price", price}};
}

QJsonObject tick(QString time, QString calls, QString puts) {
    return {{"date", "2026-05-13"}, {"tape_time", time}, {"net_call_premium", calls}, {"net_put_premium", puts}};
}
AnalyticsPage parse(AnalyticsKind kind, const AnalyticsQuery& query, const QJsonArray& rows) {
    return parse_analytics(kind, query, {{"data", rows}});
}
} // namespace

class TestQuantDataAnalytics : public QObject {
    Q_OBJECT

  private slots:
    void endpoints_and_supported_filters() {
        auto query = query_for("spx");
        const auto gamma = analytics_endpoint(AnalyticsKind::Gamma, query, 2);
        QCOMPARE(gamma.scheme(), QString("https"));
        QCOMPARE(gamma.host(), QString("api.unusualwhales.com"));
        QCOMPARE(gamma.path(), QString("/api/stock/SPX/spot-exposures/strike"));
        const auto qs = QUrlQuery(gamma);
        QCOMPARE(qs.queryItemValue("date"), QString("2026-05-13"));
        QCOMPARE(qs.queryItemValue("limit"), QString("500"));
        QCOMPARE(qs.queryItemValue("page"), QString("2"));
        QVERIFY(!qs.hasQueryItem("expirations[]"));
        QVERIFY(!analytics_endpoint(AnalyticsKind::Nodes, query).isValid());

        const auto drift = analytics_endpoint(AnalyticsKind::Drift, query);
        QCOMPARE(drift.path(), QString("/api/stock/SPX/net-prem-ticks"));
        QCOMPARE(QUrlQuery(drift).queryItems().size(), 1);
        QVERIFY(!analytics_endpoint(AnalyticsKind::Drift, query, 1).isValid());

        query.expiration = QDate(2026, 5, 15);
        for (auto kind : {AnalyticsKind::Nodes, AnalyticsKind::Gamma}) {
            const auto expiry = analytics_endpoint(kind, query);
            QCOMPARE(expiry.path(), QString("/api/stock/SPX/spot-exposures/expiry-strike"));
            QCOMPARE(QUrlQuery(expiry).queryItemValue("expirations[]"), QString("2026-05-15"));
        }
        QVERIFY(!analytics_endpoint(AnalyticsKind::Drift, query).isValid());
        QVERIFY(!analytics_endpoint(AnalyticsKind::Nodes, query, -1).isValid());
        query.expiration = QDate(2026, 5, 12);
        QVERIFY(!validate_analytics(AnalyticsKind::Nodes, query).isEmpty());
        query.session_date = QDate(2025, 1, 15);
        QVERIFY(!validate_analytics(AnalyticsKind::Nodes, query).isEmpty());
        for (const auto& week : {"SPXW", "NDXP", "RUTW", "VIXW"})
            QVERIFY(!validate_analytics(AnalyticsKind::Gamma, query_for(week)).isEmpty());
    }

    void signed_oi_gamma_and_latest_reference() {
        auto q = query_for();
        const auto latest = exposure("5975.125", "40", "-42", "2026-05-13T17:00:00Z", "5975.625");
        auto earlier = exposure();
        earlier.insert("put_gamma_vol", -999999); // volume-based exposures never enter the OI calculation.
        const auto p = parse(AnalyticsKind::Gamma, q, {latest, earlier});
        QVERIFY2(p.error.isEmpty(), qPrintable(p.error));
        QCOMPARE(p.ticker, QString("SPX"));
        QCOMPARE(p.strikes.size(), 2);
        QCOMPARE(p.strikes.front().strike, 5975.125);
        QVERIFY(p.strikes.front().gex == -2.);
        QVERIFY(p.strikes.back().gex == 125.);
        QVERIFY(p.spot == 5975.625);
        QCOMPARE(p.as_of.toUTC().toString(Qt::ISODate), QString("2026-05-13T17:00:00Z"));
        QVERIFY(!p.quote_time.isValid());

        auto same_time = latest;
        same_time.insert("strike", 6000);
        same_time.insert("price", 9999);
        const auto unclear = parse(AnalyticsKind::Gamma, q, {same_time, latest, earlier});
        QVERIFY(unclear.error.isEmpty());
        QVERIFY(!unclear.spot && unclear.strikes.size() == 3);
        auto missing = latest;
        missing.remove("price");
        const auto no_price = parse(AnalyticsKind::Gamma, q, {missing, earlier});
        QVERIFY(no_price.error.isEmpty() && !no_price.spot);
        missing.remove("time");
        const auto undated = parse(AnalyticsKind::Gamma, q, {missing});
        QVERIFY(undated.error.isEmpty() && !undated.spot && !undated.as_of.isValid());
        q.expiration = QDate(2026, 5, 15);
        auto exact = earlier;
        exact.insert("expiry", QStringLiteral("2026-05-15"));
        QVERIFY(parse(AnalyticsKind::Nodes, q, {exact}).error.isEmpty());
        exact.insert("expiry", QStringLiteral("2026-05-22"));
        QVERIFY(!parse(AnalyticsKind::Nodes, q, {exact}).error.isEmpty());
    }

    void minute_net_premium() {
        const auto q = query_for();
        auto first = tick("2026-05-13 16:00:00+00:00", "-50.25", "20.55");
        first.insert("close", "5972.75");
        auto next = tick("2026-05-13T16:01:00Z", "70.25", "-45.55");
        next.insert("close", QJsonValue::Null); // index price is optional without CBOE index access.
        const auto p = parse(AnalyticsKind::Drift, q, {next, first});
        QVERIFY2(p.error.isEmpty(), qPrintable(p.error));
        QCOMPARE(p.drift.size(), 2);
        QCOMPARE(p.drift.front().calls, -50.25);
        QCOMPARE(p.drift.front().puts, 20.55);
        QCOMPARE(p.drift.back().calls, 20.);
        QCOMPARE(p.drift.back().puts, -25.);
        QCOMPARE(p.drift.front().time.secsTo(p.drift.back().time), 60LL);
        QVERIFY(p.drift.front().spot == 5972.75 && !p.drift.back().spot && !p.spot && !p.quote_time.isValid());
        QCOMPARE(p.as_of, p.drift.back().time);
        next.insert("net_put_premium", 20.);
        const auto updated = parse(AnalyticsKind::Drift, q, {first, next});
        QCOMPARE(updated.drift.size(), 2);
        QCOMPARE(updated.drift.back().puts, 40.55);
    }

    void malformed_responses_clear_entire_book() {
        const auto q = query_for();
        for (auto kind : {AnalyticsKind::Gamma, AnalyticsKind::Drift}) {
            QVERIFY(!parse_analytics(kind, q, {}).error.isEmpty());
            QVERIFY(parse(kind, q, {}).error.isEmpty());
            QVERIFY(!parse(kind, q, {5}).error.isEmpty());
        }
        const auto valid = exposure("5000");
        for (const auto& bad : {exposure("5000.00"), exposure("5900", "1e308", "1e308"), exposure("5900", "NaN", "120"),
                                exposure("5900", "120", ""), exposure("5900", "0", "40", "2026-05-13T12:00:00"),
                                exposure("5900", "0", "40", "2026-05-14T18:30:00Z")}) {
            auto p = parse(AnalyticsKind::Gamma, q, {valid, bad});
            QVERIFY(!p.error.isEmpty() && p.strikes.isEmpty() && !p.spot && !p.as_of.isValid());
        }
        auto foreign = exposure();
        foreign.insert("ticker", "SPY");
        QVERIFY(!parse(AnalyticsKind::Gamma, q, {foreign}).error.isEmpty());
        const auto a = tick("2026-05-13T16:00:00Z", "1", "2");
        auto missing_leg = tick("2026-05-13T16:01:00Z", "1", "2");
        missing_leg.remove("net_call_premium");
        for (const auto& bad :
             {a, missing_leg, tick("2026-05-13T16:01:02Z", "1", "2"), tick("2026-05-12T16:01:00Z", "1", "2")}) {
            const auto p = parse(AnalyticsKind::Drift, q, {a, bad});
            QVERIFY(!p.error.isEmpty() && p.drift.isEmpty() && !p.spot);
        }
        const auto invalid =
            QJsonDocument::fromJson(R"({"data":[{"strike":"5000","call_gamma_oi":"4","put_gamma_oi":null}]})");
        QVERIFY(!parse_analytics(AnalyticsKind::Gamma, q, invalid.object()).error.isEmpty());
    }

    void offline_examples_and_contract_identity() {
        for (const auto& symbol : {"SPX", "SPY", "NDX", "QQQ"}) {
            auto q = query_for(symbol);
            auto next = q;
            q.expiration = QDate(2026, 5, 15);
            next.expiration = QDate(2026, 5, 22);
            const auto all = sample_analytics(AnalyticsKind::Gamma, query_for(symbol));
            const auto first = sample_analytics(AnalyticsKind::Nodes, q);
            const auto second = sample_analytics(AnalyticsKind::Nodes, next);
            QCOMPARE(all.strikes.size(), 13);
            QCOMPARE(first.strikes.size(), 13);
            QCOMPARE(second.strikes.size(), 13);
            for (int i = 0; i < 13; ++i) {
                QCOMPARE(*all.strikes[i].gex, *first.strikes[i].gex + *second.strikes[i].gex);
                QCOMPARE(all.strikes[i].strike, first.strikes[i].strike);
            }
            QCOMPARE(all.as_of.time(), QTime(14, 30));
            const auto drift = sample_analytics(AnalyticsKind::Drift, query_for(symbol));
            QCOMPARE(drift.drift.size(), 60);
            QCOMPARE(drift.drift.front().time.time(), QTime(9, 30));
            QCOMPARE(drift.drift.back().time.time(), QTime(10, 29));
            QVERIFY(!sample_analytics(AnalyticsKind::Drift, q).error.isEmpty());
        }
        const auto spy = sample_analytics(AnalyticsKind::Drift, query_for("SPY"));
        QCOMPARE(spy.drift.back().calls, 390000.);
        QCOMPARE(spy.drift.back().puts, -102000.);
        for (const auto& future : {"/ES", "ES=F", "CME:NQ", ""}) {
            QVERIFY(!validate_analytics(AnalyticsKind::Gamma, query_for(future)).isEmpty());
        }
        QVERIFY(
            sample_analytics(AnalyticsKind::Gamma, query_for("ES")).strikes.isEmpty()); // Never silently source SPX.
        auto weekend = query_for();
        weekend.session_date = QDate(2026, 5, 16);
        QVERIFY(sample_analytics(AnalyticsKind::Gamma, weekend).strikes.isEmpty());
    }
};

QTEST_APPLESS_MAIN(TestQuantDataAnalytics)
#include "tst_quantdata_analytics.moc"
