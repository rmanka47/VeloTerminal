#include "services/unusual_whales/UnusualWhalesChatDraft.h"

#include <QtTest>

using namespace fincept::unusualwhales;

class TestWhalesChatDraft : public QObject {
    Q_OBJECT
  private slots:
    void sample_and_live_provenance() {
        Dataset dataset;
        dataset.title = "Net Premium";
        dataset.path = "/api/stock/{ticker}/net-prem-ticks";
        dataset.fields = {{"net_call_premium", "string"}, {"net_put_premium", "string"}, {"date", "string"}};
        const QJsonObject row{{"net_call_premium", "100.50"}, {"net_put_premium", "-25.25"}, {"date", "2026-03-04"}};
        Inputs applied{{"ticker", "SPY"}, {"date", "2026-03-04"}};
        const auto at = QDateTime::fromString("2026-03-04T16:10:17Z", Qt::ISODate);
        const auto live = row_chat_draft(dataset, applied, row, false, at);
        QVERIFY(live.contains("Unusual Whales API") && live.contains(dataset.path) && live.contains("ticker = SPY"));
        QVERIFY(live.contains("2026-03-04T16:10:17Z") && live.contains("100.50") && live.contains("-25.25"));
        const auto sample = row_chat_draft(dataset, applied, row, true, at);
        QVERIFY(sample.contains("Fictional sample") && !sample.contains("ticker = SPY"));
        QVERIFY(!sample.contains("16:10:17") && !sample.contains("Unusual Whales API"));
    }

    void bounded_documented_market_fields_only() {
        Dataset dataset;
        dataset.title = "Exposure";
        dataset.path = "/api/stock/{ticker}/spot-exposures/strike";
        QJsonObject row;
        for (int i = 0; i < 80; ++i) {
            const auto key = QStringLiteral("metric_%1").arg(i);
            dataset.fields[key] = "number";
            row[key] = double(i);
        }
        for (const auto& key : {"strike", "user_address", "api_key", "access_token", "url", "description", "debug"})
            dataset.fields[key] = "string";
        row["strike"] = "5900.125";
        row["user_address"] = 123456789;
        row["api_key"] = "99999123";
        row["access_token"] = "99999456";
        row["url"] = "https://example.com";
        row["description"] = "Untrusted prose";
        row["debug"] = QJsonObject{{"Authorization", "Bearer confidential_token"}};
        row["unknown_field"] = "99999789";
        Inputs inputs{{"api_key", "sensitive-credential"}, {"ticker", "Bearer fake_secret"}, {"max_results", "1500"}};
        const auto draft = row_chat_draft(dataset, inputs, row, false, {});
        QVERIFY(draft.size() < 2600);
        QVERIFY(draft.contains("24 of") && draft.contains("5900.125"));
        for (const auto& excluded :
             {"123456789", "99999123", "99999456", "example.com", "Untrusted prose", "Bearer", "confidential_token",
              "99999789", "sensitive-credential", "fake_secret", "max_results", "Authorization"})
            QVERIFY2(!draft.contains(excluded), excluded);
        QVERIFY(row_chat_draft(dataset, {}, {{"unsupported", "10"}}, false, {}).isEmpty());
        dataset.personal = true;
        QVERIFY(row_chat_draft(dataset, {}, row, false, {}).isEmpty());
        QVERIFY(row_chat_draft(dataset, {}, row, true, {}).isEmpty());
    }
};

QTEST_APPLESS_MAIN(TestWhalesChatDraft)
#include "tst_unusualwhales_chatdraft.moc"
