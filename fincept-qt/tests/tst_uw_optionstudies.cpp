#include "services/unusual_whales/ChartOptionsStudies.h"

#include <QJsonArray>
#include <QSet>
#include <QUrlQuery>
#include <QtTest>

#include <cmath>

using namespace fincept::uwstudies;

namespace {
const QDate day(2026, 8, 20);
Query chart(const QString& id) {
    return {id, QStringLiteral("SPY"), day};
}

QJsonObject premium(const QString& time, const QJsonValue& calls, const QJsonValue& puts) {
    return {{"timestamp", time}, {"net_call_premium", calls}, {"net_put_premium", puts}};
}

QJsonObject rows(const QJsonArray& observations) {
    return {{"data", observations}};
}

QJsonObject levels() {
    return {{"call_wall", "600"},
            {"put_wall", "550"},
            {"gamma_flip", "560"},
            {"gamma_magnet", "575"},
            {"nearby_flips", QJsonArray{"560", "561.5", "572"}},
            {"source", "vol"},
            {"date", "2026-08-20"},
            {"time", "2026-08-20T13:35:11.482Z"}};
}

QJsonObject expiry() {
    const auto observations = QJsonArray{premium("2026-08-20T14:00:00Z", 22, -4)};
    const QJsonObject group{{"tide_type", "all"}, {"moneyness", "all"}, {"data", observations}};
    return {{"date", "2026-08-20"},
            {"moneyness", QJsonArray{"all"}},
            {"tide_type", QJsonArray{"all"}},
            {"expiration", QJsonArray{"zero_dte"}},
            {"data", QJsonArray{group}}};
}
} // namespace

class OptionStudiesTest : public QObject {
    Q_OBJECT
  private slots:
    void registryAndSamples() {
        QSet<QString> ids;
        int overlays = 0;
        for (const auto& study : registry()) {
            QVERIFY(!ids.contains(study.id));
            ids.insert(study.id);
            QVERIFY(!study.name.isEmpty() && !study.scope.isEmpty() && !study.unit.isEmpty());
            const auto q = chart(study.id);
            const auto url = endpoint(q);
            QCOMPARE(url.scheme(), "https");
            QCOMPARE(url.host(), "api.unusualwhales.com");
            QCOMPARE(QUrlQuery(url).queryItemValue("date"), "2026-08-20");
            const auto result = sample(q);
            QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
            QVERIFY(result.as_of.isValid());
            if (study.price_overlay) {
                ++overlays;
                QVERIFY(!result.levels.isEmpty() && result.series.isEmpty());
            } else {
                QCOMPARE(result.series.size(), 2);
                QCOMPARE(result.series.first().points.size(), 390);
                QVERIFY(result.levels.isEmpty());
            }
        }
        QCOMPARE(ids.size(), 10);
        QCOMPARE(overlays, 2);
        auto invalid = chart("delta_flow");
        invalid.ticker = "SPY/other";
        QVERIFY(endpoint(invalid).isEmpty());
        QVERIFY(endpoint({"other", "SPY", day}).isEmpty());
        QVERIFY(endpoint({"gex_vol", "SPY", {}}).isEmpty());
        QCOMPARE(endpoint({"gex_oi", "brk.b", day}).path(), "/api/stock/BRK.B/gex-levels");
        QCOMPARE(QUrlQuery(endpoint(chart("gex_oi"))).queryItemValue("source"), "oi");
        QCOMPARE(QUrlQuery(endpoint(chart("gex_vol"))).queryItemValue("source"), "vol");
        QCOMPARE(endpoint(chart("etf_tide")).path(), "/api/market/SPY/etf-tide");
        QCOMPARE(endpoint(chart("market_tide")).path(), "/api/market/market-tide");
        QCOMPARE(endpoint({"market_tide", "QQQ", day}), endpoint(chart("market_tide")));
        QCOMPARE(endpoint(chart("weekly_flow")).path(), "/api/net-flow/expiry");
        QCOMPARE(QUrlQuery(endpoint(chart("weekly_flow"))).queryItemValue("expiration"), "weekly");
        QVERIFY(!sample({"etf_tide", "SPX", day}).error.isEmpty());
        QVERIFY(!sample({"gex_oi", "AAPL", day}).error.isEmpty());
        QVERIFY(sample({"gex_oi", "SPX", day}).levels.first().price > 5900);
    }

    void gammaSnapshot() {
        const auto q = chart("gex_vol");
        auto obj = levels();
        auto r = parse(q, {{"data", obj}});
        QVERIFY2(r.error.isEmpty(), qPrintable(r.error));
        QCOMPARE(r.levels.size(), 6);
        QCOMPARE(r.levels[0].price, 600);
        QCOMPARE(r.levels[1].price, 550);
        QCOMPARE(r.levels[2].price, 560);
        QCOMPARE(r.levels[3].price, 575);
        QCOMPARE(r.levels[4].price, 561.5);
        QCOMPARE(r.levels[5].price, 572);
        QCOMPARE(r.as_of.toUTC().time(), QTime(13, 35, 11, 482));
        QVERIFY(!parse(chart("gex_oi"), {{"data", obj}}).error.isEmpty());
        obj["gamma_flip"] = QJsonValue::Null;
        obj["nearby_flips"] = QJsonValue::Null;
        QCOMPARE(parse(q, {{"data", obj}}).levels.size(), 3);
        obj["call_wall"] = 0;
        QVERIFY(!parse(q, {{"data", obj}}).error.isEmpty());
        obj = levels();
        obj["time"] = "2026-08-20T02:35:00Z"; // still August 19 in New York
        QVERIFY(!parse(q, {{"data", obj}}).error.isEmpty());
        obj = levels();
        obj["source"] = "oi";
        obj["date"] = "2026-08-19";
        QVERIFY(!parse(chart("gex_oi"), {{"data", obj}}).error.isEmpty());
    }

    void marketTimeAndScope() {
        const auto q = chart("market_tide");
        const auto a = premium("2026-08-20T09:30:00-04:00", "50", -9);
        const auto b = premium("2026-08-20 13:31:00+00:00", QJsonValue::Null, 0);
        auto r = parse(q, rows({b, a}));
        QVERIFY2(r.error.isEmpty(), qPrintable(r.error));
        QCOMPARE(r.series.size(), 2);
        QCOMPARE(r.series[0].points[0].y(), 50.);
        QVERIFY(std::isnan(r.series[0].points[1].y()));
        QCOMPARE(r.series[1].points[1].y(), 0.);
        QCOMPARE(r.as_of.toUTC().time(), QTime(13, 31));
        auto fourth = b;
        fourth["timestamp"] = "2026-08-20T13:33:00Z";
        const auto gap = parse(q, rows({a, fourth}));
        QCOMPARE(gap.series[1].points.size(), 3);
        QVERIFY(std::isnan(gap.series[1].points[1].y()));
        QVERIFY(!parse(q, rows({a, a})).error.isEmpty());
        auto invalid = a;
        invalid["timestamp"] = "2026-08-20T09:30:00";
        QVERIFY(!parse(q, rows({invalid})).error.isEmpty());
        invalid["timestamp"] = "2026-08-20T02:30:00Z";
        QVERIFY(!parse(q, rows({invalid})).error.isEmpty());
        invalid = a;
        invalid["net_call_premium"] = "invalid";
        QVERIFY(!parse(q, rows({invalid})).error.isEmpty());
        QVERIFY(!parse(q, rows({})).error.isEmpty());
    }

    void tickerCumulativePremium() {
        auto a = premium("2026-08-20T13:30:00Z", "100", "-50");
        auto b = premium("2026-08-20T13:31:00Z", "-30", "20");
        for (auto* row : {&a, &b}) {
            row->insert("tape_time", row->take("timestamp"));
            row->insert("ticker", "SPY");
        }
        const auto q = chart("net_premium");
        const auto r = parse(q, rows({b, a}));
        QVERIFY2(r.error.isEmpty(), qPrintable(r.error));
        QCOMPARE(r.series[0].points[1].y(), 70.);
        QCOMPARE(r.series[1].points[1].y(), -30.);
        b["ticker"] = "QQQ";
        QVERIFY(!parse(q, rows({a, b})).error.isEmpty());
    }

    void filteredExpiry() {
        auto obj = expiry();
        auto r = parse(chart("zero_dte"), obj);
        QVERIFY2(r.error.isEmpty(), qPrintable(r.error));
        QCOMPARE(r.series[1].points[0].y(), -4.);
        QVERIFY(!parse(chart("weekly_flow"), obj).error.isEmpty());
        obj["expiration"] = QJsonArray{"weekly"};
        QVERIFY(parse(chart("weekly_flow"), obj).error.isEmpty());
        obj["moneyness"] = QJsonArray{"otm"};
        QVERIFY(!parse(chart("weekly_flow"), obj).error.isEmpty());
        obj = expiry();
        auto group = obj["data"].toArray().first().toObject();
        group["tide_type"] = "etf_only";
        obj["data"] = QJsonArray{group};
        QVERIFY(!parse(chart("zero_dte"), obj).error.isEmpty());
    }

    void ratiosAndGreeks() {
        QJsonObject row{{"timestamp", "2026-08-20T14:00:00Z"},
                        {"ticker", "SPY"},
                        {"nope", "-.000648"},
                        {"nope_fill", "-.000434"},
                        {"dir_delta_flow", "-43593.96"},
                        {"otm_dir_delta_flow", "14947.51"},
                        {"dir_vega_flow", "31243.04"},
                        {"otm_dir_vega_flow", "11421.03"}};
        const auto payload = rows({row});
        auto r = parse(chart("nope"), payload);
        QVERIFY2(r.error.isEmpty(), qPrintable(r.error));
        QCOMPARE(r.series[0].points[0].y(), -.000648);
        QCOMPARE(r.series[1].points[0].y(), -.000434);
        QCOMPARE(parse(chart("delta_flow"), payload).series[0].points[0].y(), -43593.96);
        QCOMPARE(parse(chart("vega_flow"), payload).series[1].points[0].y(), 11421.03);
        row["ticker"] = "QQQ";
        QVERIFY(!parse(chart("delta_flow"), rows({row})).error.isEmpty());
    }
};

QTEST_GUILESS_MAIN(OptionStudiesTest)
#include "tst_uw_optionstudies.moc"
