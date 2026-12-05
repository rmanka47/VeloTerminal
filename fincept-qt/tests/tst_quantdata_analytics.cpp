#include "services/quant_data/QuantDataAnalytics.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QtTest>

using namespace fincept::quantdata;

namespace {

AnalyticsQuery query_for(const QString& ticker = "SPX") {
    AnalyticsQuery query;
    query.ticker = ticker;
    query.session_date = QDate(2026, 5, 13);
    return query;
}

QJsonObject object(const QByteArray& json) {
    return QJsonDocument::fromJson(json).object();
}

// Synthetic amounts in the documented exposureMap layout. A positive put contribution checks
// that the parser preserves the provider's sign even when that sign differs between expiries.
const QByteArray exposure = R"({
    "data":{"SPX":{"stockPrice":5972.5,"exposureMap":{
        "2026-05-15":{"5975.0":{"callExposure":180,"putExposure":-55},"5980":{"putExposure":-95}},
        "2026-05-22":{"5975":{"putExposure":10},"5960":{"callExposure":42}}
    }},"SPY":{"stockPrice":599.0,"exposureMap":{"2026-05-15":{"600":{"callExposure":1000}}}}}
})";

} // namespace

class TestQuantDataAnalytics : public QObject {
    Q_OBJECT

  private slots:
    void request_filters_and_modes() {
        auto query = query_for();
        for (const auto kind : {AnalyticsKind::Gamma, AnalyticsKind::Drift, AnalyticsKind::Nodes}) {
            const bool drift = kind == AnalyticsKind::Drift;
            const auto endpoint = analytics_endpoint(kind);
            QCOMPARE(endpoint.scheme(), QString("https"));
            QCOMPARE(endpoint.host(), QString("api.quantdata.us"));
            QCOMPARE(endpoint.path(),
                     drift ? QString("/v1/options/tool/net-drift") : QString("/v1/options/tool/exposure-by-strike"));
            const auto body = analytics_request_body(kind, query);
            QCOMPARE(body.value("sessionDate").toString(), QString("2026-05-13"));
            QCOMPARE(body.value("filter").toObject().value("ticker").toString(), QString("SPX"));
            QVERIFY(!body.value("filter").toObject().contains("expirationDates"));
            QVERIFY(!body.contains("snapshotTime"));
            if (drift) {
                QCOMPARE(body.value("aggregationPeriod").toString(), QString("5m"));
                QVERIFY(!body.contains("greekMode"));
            } else {
                QCOMPARE(body.value("greekMode").toString(), QString("GAMMA"));
                QCOMPARE(body.value("representationMode").toString(), QString("PER_ONE_PERCENT_MOVE"));
            }
            auto expiring = query;
            expiring.expiration = QDate(2026, 5, 15);
            const auto filter = analytics_request_body(kind, expiring).value("filter").toObject();
            QCOMPARE(filter.value("expirationDates").toArray(), QJsonArray{"2026-05-15"});
        }
    }

    void signed_strikes_across_expirations() {
        auto query = query_for();
        const auto page = parse_analytics(AnalyticsKind::Gamma, query, object(exposure));
        QVERIFY2(page.error.isEmpty(), qPrintable(page.error));
        QCOMPARE(page.strikes.size(), 3);
        QVERIFY(page.spot == 5972.5);
        QVERIFY(!page.quote_time.isValid());
        QCOMPARE(page.strikes.at(0).strike, 5960.);
        QCOMPARE(page.strikes.at(1).strike, 5975.);
        QCOMPARE(page.strikes.at(2).strike, 5980.);
        QVERIFY(page.strikes.at(0).gex == 42.);
        QVERIFY(page.strikes.at(1).gex == 135.); // 180 - 55 + 10; SPY never enters the total.
        QVERIFY(page.strikes.at(2).gex == -95.);

        query.expiration = QDate(2026, 5, 15);
        const auto friday = parse_analytics(AnalyticsKind::Gamma, query, object(exposure));
        QVERIFY2(friday.error.isEmpty(), qPrintable(friday.error));
        QCOMPARE(friday.strikes.size(), 2);
        QVERIFY(friday.strikes.at(0).gex == 125.);
        QVERIFY(friday.strikes.at(1).gex == -95.);
        query.expiration = QDate(2026, 5, 29);
        const auto other = parse_analytics(AnalyticsKind::Gamma, query, object(exposure));
        QVERIFY2(other.error.isEmpty(), qPrintable(other.error));
        QVERIFY(other.strikes.isEmpty());
        QVERIFY(!other.spot);
    }

    void cumulative_drift_and_revised_bucket() {
        auto buckets = object(R"({
            "1778681100000":{"netCallPremium":-40,"netPutPremium":55,"stockPrice":5975.75},
            "1778680800000":{"netCallPremium":100,"netPutPremium":-20,"stockPrice":5972.5},
            "1778681400000":{"netCallPremium":-70,"netPutPremium":-15}
        })");
        const auto query = query_for();
        const auto page = parse_analytics(AnalyticsKind::Drift, query, {{"data", buckets}});
        QVERIFY2(page.error.isEmpty(), qPrintable(page.error));
        QCOMPARE(page.drift.size(), 3);
        const auto& first = page.drift.at(0);
        const auto& second = page.drift.at(1);
        const auto& third = page.drift.at(2);
        QCOMPARE(first.time.toMSecsSinceEpoch(), qint64(1778680800000));
        QVERIFY(first.time < second.time && second.time < third.time);
        QCOMPARE(first.calls, 100.);
        QCOMPARE(first.puts, -20.);
        QCOMPARE(second.calls, 60.);
        QCOMPARE(second.puts, 35.);
        QCOMPARE(third.calls, -10.);
        QCOMPARE(third.puts, 20.);
        QVERIFY(second.spot == 5975.75);
        QVERIFY(!third.spot);

        buckets.insert("1778681400000", QJsonObject{{"netCallPremium", -20}, {"netPutPremium", 0}});
        const auto revised = parse_analytics(AnalyticsKind::Drift, query, {{"data", buckets}});
        QVERIFY2(revised.error.isEmpty(), qPrintable(revised.error));
        QCOMPARE(revised.drift.size(), 3);
        QCOMPARE(revised.drift.last().calls, 40.);
        QCOMPARE(revised.drift.last().puts, 35.);
    }

    void sample_consistency_and_instrument_identity() {
        const auto query = query_for("spx");
        auto near = query;
        near.expiration = QDate(2026, 5, 15);
        auto far = query;
        far.expiration = QDate(2026, 5, 22);
        const auto all = sample_analytics(AnalyticsKind::Gamma, query);
        const auto one = sample_analytics(AnalyticsKind::Gamma, near);
        const auto two = sample_analytics(AnalyticsKind::Gamma, far);
        QCOMPARE(all.ticker, QString("SPX"));
        QVERIFY(all.spot == 5972.5);
        QVERIFY(!all.strikes.isEmpty());
        QCOMPARE(one.strikes.size(), all.strikes.size());
        QCOMPARE(two.strikes.size(), all.strikes.size());
        for (qsizetype i = 0; i < all.strikes.size(); ++i) {
            QCOMPARE(all.strikes[i].strike, one.strikes[i].strike);
            QCOMPARE(all.strikes[i].strike, two.strikes[i].strike);
            QVERIFY(all.strikes[i].gex && one.strikes[i].gex && two.strikes[i].gex);
            QCOMPARE(*all.strikes[i].gex, *one.strikes[i].gex + *two.strikes[i].gex);
        }

        const auto drift = sample_analytics(AnalyticsKind::Drift, query);
        QCOMPARE(drift.drift.size(), 60);
        QCOMPARE(drift.drift.front().time.time(), QTime(9, 30));
        QCOMPARE(drift.drift.back().time.time(), QTime(14, 25));
        QCOMPARE(drift.quote_time.time(), QTime(14, 30));
        QCOMPARE(drift.drift.back().calls, 3900000.);
        QCOMPARE(drift.drift.back().puts, -1020000.);
        const auto near_drift = sample_analytics(AnalyticsKind::Drift, near);
        const auto far_drift = sample_analytics(AnalyticsKind::Drift, far);
        QCOMPARE(near_drift.drift.size(), drift.drift.size());
        QCOMPARE(far_drift.drift.size(), drift.drift.size());
        for (qsizetype i = 0; i < drift.drift.size(); ++i) {
            QCOMPARE(drift.drift[i].calls, near_drift.drift[i].calls + far_drift.drift[i].calls);
            QCOMPARE(drift.drift[i].puts, near_drift.drift[i].puts + far_drift.drift[i].puts);
        }

        const auto spy = sample_analytics(AnalyticsKind::Gamma, query_for("SPY"));
        QVERIFY(spy.spot == 597.25);
        QCOMPARE(spy.ticker, QString("SPY"));
        auto es = query_for("ES");
        QVERIFY(validate_analytics(AnalyticsKind::Gamma, es).isEmpty()); // ES is also a US equity ticker.
        QVERIFY(!sample_analytics(AnalyticsKind::Gamma, es).spot);       // Never substitute a sample SPX quote.
        for (const auto& symbol : {"ES=F", "/ES", "CME:ES", ""}) {
            auto future = query_for(symbol);
            QVERIFY(!validate_analytics(AnalyticsKind::Gamma, future).isEmpty());
        }
        auto weekend = query;
        weekend.session_date = QDate(2026, 5, 16);
        const auto empty = sample_analytics(AnalyticsKind::Gamma, weekend);
        QVERIFY(empty.strikes.isEmpty() && !empty.spot && !empty.quote_time.isValid());
    }

    void empty_and_malformed_payloads() {
        const auto query = query_for();
        for (auto kind : {AnalyticsKind::Gamma, AnalyticsKind::Drift}) {
            const auto empty = parse_analytics(kind, query, object(R"({"data":{}})"));
            QVERIFY2(empty.error.isEmpty(), qPrintable(empty.error));
            QVERIFY(empty.strikes.isEmpty() && empty.drift.isEmpty() && !empty.spot);
            const auto broken = parse_analytics(kind, query, object(R"({"data":[]})"));
            QVERIFY(!broken.error.isEmpty());
        }
        const auto foreign = parse_analytics(
            AnalyticsKind::Gamma, query,
            object(R"({"data":{"SPY":{"stockPrice":500,"exposureMap":{"2026-05-15":{"500":{"callExposure":100}}}}}})"));
        QVERIFY(foreign.strikes.isEmpty() && !foreign.spot);
        for (const QByteArray invalid_cells : {R"({"5975":{"callExposure":4},"5975.0":{"putExposure":-3}})",
                                               R"({"5975":{"callExposure":4},"5980":{"putExposure":"bad"}})",
                                               R"({"5975":{"callExposure":1e308,"putExposure":1e308}})"}) {
            const auto malformed =
                object(R"({"data":{"SPX":{"stockPrice":5972.5,"exposureMap":{"2026-05-15":)" + invalid_cells + "}}}}");
            const auto rejected = parse_analytics(AnalyticsKind::Gamma, query, malformed);
            QVERIFY(!rejected.error.isEmpty());
            QVERIFY(rejected.strikes.isEmpty() && !rejected.spot);
        }
        for (
            const QByteArray bad :
            {R"({"data":{"not-a-timestamp":{"netCallPremium":20,"netPutPremium":0}}})",
             R"({"data":{"1778680800000":{"netCallPremium":20,"netPutPremium":0},"1778681100000":{"netPutPremium":5}}})",
             R"({"data":{"1778680800000":{"netCallPremium":"invalid","netPutPremium":5}}})"}) {
            const auto broken = parse_analytics(AnalyticsKind::Drift, query, object(bad));
            QVERIFY(!broken.error.isEmpty());
            QVERIFY(broken.drift.isEmpty()); // A damaged response must not look like a partial signal.
        }
    }
};

QTEST_APPLESS_MAIN(TestQuantDataAnalytics)
#include "tst_quantdata_analytics.moc"
