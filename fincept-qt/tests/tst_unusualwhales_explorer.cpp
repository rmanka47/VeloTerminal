#include "services/unusual_whales/UnusualWhalesExplorerData.h"

#include <QSet>
#include <QTest>
#include <QUrlQuery>

using namespace fincept::unusualwhales;
namespace {
Dataset lookup(const QString& path) {
    for (const auto& d : datasets())
        if (d.path == path)
            return d;
    return {};
}
} // namespace
class TestUnusualWhalesExplorer : public QObject {
    Q_OBJECT
  private slots:
    void approved_catalog_loads() {
        QCOMPARE(datasets().size(), 249);
        QSet<QString> paths;
        int samples = 0;
        for (const auto& d : datasets()) {
            QVERIFY(!paths.contains(d.path));
            if (!d.sample.isEmpty()) {
                ++samples;
                QVERIFY(!d.personal);
                for (const auto& row : d.sample) {
                    const auto fields = row.toObject();
                    for (auto it = fields.begin(); it != fields.end(); ++it)
                        QVERIFY2(d.fields.contains(it.key()), qPrintable(d.path + " " + it.key()));
                }
            }
            paths.insert(d.path);
            QVERIFY(!d.title.isEmpty() && !d.group.isEmpty());
            QVERIFY(d.path.startsWith("/api/"));
            QVERIFY(d.documentation.host() == "api.unusualwhales.com");
            if (d.path.startsWith("/api/portfolio/") || d.path.startsWith("/api/watchlists/") ||
                d.path == "/api/alerts" || d.path == "/api/alerts/configuration")
                QVERIFY(d.personal);
            for (const auto& p : d.parameters)
                if (p.value("path").toBool())
                    QVERIFY(d.path.contains("{" + p.value("name").toString() + "}"));
        }
        QCOMPARE(samples, 12);
        QVERIFY(paths.contains("/api/futures/{contract}/candles"));
        QVERIFY(paths.contains("/api/stock/{ticker}/greek-exposure/strike-expiry"));
        QVERIFY(paths.contains("/api/stock/{ticker}/volatility/term-structure"));
        QVERIFY(paths.contains("/api/darkpool/recent"));
        QVERIFY(paths.contains("/api/screener/option-contracts"));
        QVERIFY(!request_for(lookup("/api/option-trades/full-tape/{date}"), {{"date", "2025-01-03"}}).error.isEmpty());
        QVERIFY(!request_for(Dataset{}, {}).error.isEmpty());
    }
    void validated_paths_and_values() {
        const auto d = lookup("/api/futures/{contract}/candles");
        QVERIFY(!request_for(d, {}).error.isEmpty());
        for (const QString bad : {"..", "../portfolio", "out\\side", "A%2FB", "X/Y"})
            QVERIFY(!request_for(d, {{"contract", bad}}).error.isEmpty());
        QVERIFY(!request_for(d, {{"contract", "ESU6"}, {"interval", "bogus"}}).error.isEmpty());
        const auto r = request_for(d, {{"contract", "ESU6"}, {"interval", "5m"}, {"token", "should-never-be-in-url"}});
        QVERIFY2(r.error.isEmpty(), qPrintable(r.error));
        QCOMPARE(r.url.toString(), "https://api.unusualwhales.com/api/futures/ESU6/candles?interval=5m");
        auto tampered = d;
        tampered.parameters.clear();
        QVERIFY(!request_for(tampered, {}).error.isEmpty());
        tampered.path = "https://other.invalid/v1/";
        QVERIFY(!request_for(tampered, {}).error.isEmpty());
    }
    void query_bounds_and_encoding() {
        const auto d = lookup("/api/screener/option-contracts");
        auto r = request_for(d, {{"ticker_symbol", "A+B&x=1"}, {"sectors[]", "Technology,Utilities"}});
        QVERIFY2(r.error.isEmpty(), qPrintable(r.error));
        QVERIFY(r.url.toEncoded().contains("ticker_symbol=A%2BB%26x%3D1"));
        QStringList sectors;
        for (const auto& part : QUrlQuery(r.url).queryItems(QUrl::FullyDecoded))
            if (part.first == "sectors[]")
                sectors.append(part.second);
        QCOMPARE(sectors, QStringList({"Technology", "Utilities"}));
        QVERIFY(!QUrlQuery(r.url).hasQueryItem("x"));
        QVERIFY(!request_for(d, {{"limit", "100000000"}}).error.isEmpty());
        QVERIFY(request_for(d, {{"limit", "500"}}).error.isEmpty());
        QVERIFY(!request_for(d, {{"limit", "-5"}}).error.isEmpty());
        QVERIFY(!request_for(d, {{"limit", "7.5"}}).error.isEmpty());
        auto gex = lookup("/api/stock/{ticker}/greek-exposure/strike");
        QVERIFY(!request_for(gex, {{"ticker", "SPX"}, {"date", "2025-02-31"}}).error.isEmpty());
        QVERIFY(request_for(gex, {{"ticker", "SPX"}, {"date", "2025-03-03"}}).error.isEmpty());
    }
    void display_and_pagination() {
        QJsonObject data{{"data", QJsonArray{QJsonObject{{"late", 2}},
                                             QJsonObject{{"ticker", "SPY"}, {"nested", QJsonArray{1, 2}}}, "simple"}}};
        const auto rows = result_rows(data);
        QCOMPARE(rows.size(), 3);
        QCOMPARE(rows[2].toObject().value("value").toString(), "simple");
        QCOMPARE(result_columns(rows), QStringList({"ticker", "late", "nested", "value"}));
        QCOMPARE(result_rows(QJsonObject{{"data", QJsonArray{}}}).size(), 0);
        QCOMPARE(result_rows(QJsonObject{{"custom", "top-level"}}).size(), 1);
        Dataset d;
        d.parameters = {{{"name", "page"}, {"default", 1}}};
        QCOMPARE(next_inputs(d, {{"ticker", "SPY"}}, data).value("page"), "2");
        data["has_more"] = false;
        QVERIFY(next_inputs(d, {}, data).isEmpty());
        d.parameters = {{{"name", "cursor"}}};
        QJsonObject resp{{"data", QJsonArray{1}}, {"next_cursor", "opaque+&"}};
        QCOMPARE(next_inputs(d, {}, resp).value("cursor"), "opaque+&");
        QVERIFY(next_inputs(d, {{"cursor", "opaque+&"}}, resp).isEmpty());
        d.parameters = {{{"name", "offset"}}};
        QCOMPARE(next_inputs(d, {{"offset", "20"}}, resp).value("offset"), "21");
        QJsonObject insider{{"cursor", QJsonObject{{"next", "opaque+&"}, {"has_more", true}}}, {"data", QJsonArray{1}}};
        QCOMPARE(next_inputs(lookup("/api/insider/transactions"), {}, insider).value("cursor"), "opaque+&");
        auto paged = lookup("/api/stock/{ticker}/spot-exposures/strike");
        QCOMPARE(next_inputs(paged, {{"limit", "1"}}, resp).value("page"), "1");
        QVERIFY(next_inputs(paged, {{"limit", "5"}}, resp).isEmpty());
        QCOMPARE(next_inputs(lookup("/api/congress/recent-trades"), {{"limit", "1"}}, resp).value("page"), "2");
        for (const auto& sampled : {lookup("/api/futures/{contract}/candles"), lookup("/api/market/market-tide")})
            QVERIFY(!sample_rows(sampled).isEmpty() && !field_rows(sampled).isEmpty());
    }
};
QTEST_APPLESS_MAIN(TestUnusualWhalesExplorer)
#include "tst_unusualwhales_explorer.moc"
