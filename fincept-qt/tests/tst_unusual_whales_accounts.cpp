#include "services/unusual_whales/UnusualWhalesAccountActions.h"

#include <QJsonArray>
#include <QTest>

using namespace fincept::uwaccount;
namespace {
const QString id = QStringLiteral("152b4196-c3e0-4ae5-94bd-418ab677d98f");
const QJsonObject stocks{{"name", "Index list"}, {"tickers", QJsonArray{"spy", "QQQ", "SPY"}}, {"color", "blue"}};
const QJsonObject options{{"name", "Calls"}, {"chains", QJsonArray{"AAPL261218C00250000"}}};
const QJsonObject alert{{"name", "ES prices"},
                        {"noti_type", "futures_price"},
                        {"config", QJsonObject{{"product", "ES"}, {"price_target_upper", 6500}}}};
} // namespace
class TestUnusualWhalesAccounts : public QObject {
    Q_OBJECT
  private slots:
    void fixed_methods_and_destinations() {
        struct Case {
            Action action;
            QByteArray method;
            QString suffix, uuid;
            QJsonObject body;
        };
        const QList<Case> cases{{Action::CreateStocks, "POST", "/watchlists/stocks", {}, stocks},
                                {Action::ReplaceStocks, "PUT", "/watchlists/stocks/" + id, id, stocks},
                                {Action::DeleteStocks, "DELETE", "/watchlists/stocks/" + id, id, {}},
                                {Action::AddTickers,
                                 "POST",
                                 "/watchlists/stocks/" + id + "/add-tickers",
                                 id,
                                 {{"tickers", QJsonArray{"QQQ"}}}},
                                {Action::RemoveTickers,
                                 "POST",
                                 "/watchlists/stocks/" + id + "/remove-tickers",
                                 id,
                                 {{"tickers", QJsonArray{"QQQ"}}}},
                                {Action::CreateOptions, "POST", "/watchlists/options", {}, options},
                                {Action::ReplaceOptions, "PUT", "/watchlists/options/" + id, id, options},
                                {Action::DeleteOptions, "DELETE", "/watchlists/options/" + id, id, {}},
                                {Action::Alert, "POST", "/alerts/configuration", {}, alert}};
        for (const auto& c : cases) {
            const auto p = prepare(c.action, c.uuid, c.body);
            QVERIFY(p.is_ok());
            QCOMPARE(p.value().method(), c.method);
            QCOMPARE(p.value().url(), QUrl("https://api.unusualwhales.com/api" + c.suffix));
            QVERIFY(p.value().url().query().isEmpty());
        }
        const auto norm = prepare(Action::CreateStocks, {}, stocks);
        QCOMPARE(norm.value().body().value("tickers").toArray(), QJsonArray({"SPY", "QQQ"}));
        const auto existing = prepare(Action::Alert, id, alert);
        QVERIFY(existing.is_ok());
        QCOMPARE(existing.value().body().value("id").toString(), id);
    }

    void rejects_unknown_actions_and_untrusted_ids() {
        QVERIFY(prepare(static_cast<Action>(311), {}, {}).is_err());
        QVERIFY(prepare(Action::DeleteStocks, id + "/../../broker/order", {}).is_err());
        QVERIFY(prepare(Action::ReplaceOptions, "https://evil.invalid", options).is_err());
        QVERIFY(prepare(Action::CreateStocks, id, stocks).is_err());
        QVERIFY(prepare(Action::DeleteOptions, {}, {}).is_err());
        QVERIFY(prepare(Action::DeleteStocks, id, {{"side", "sell"}}).is_err());
    }

    void validates_watchlist_fields() {
        QJsonObject tmp = stocks;
        tmp["name"] = "  ";
        QVERIFY(prepare(Action::CreateStocks, {}, tmp).is_err());
        tmp = stocks;
        tmp["color"] = "violet";
        QVERIFY(prepare(Action::ReplaceStocks, id, tmp).is_err());
        tmp = stocks;
        tmp["color"] = QJsonValue::Null;
        QVERIFY(prepare(Action::ReplaceStocks, id, tmp).is_ok());
        tmp = stocks;
        tmp["tickers"] = QJsonArray{};
        QVERIFY(prepare(Action::ReplaceStocks, id, tmp).is_err());
        tmp = stocks;
        tmp["tickers"] = QJsonArray{"SPY", 23};
        QVERIFY(prepare(Action::CreateStocks, {}, tmp).is_err());
        QVERIFY(prepare(Action::AddTickers, id, stocks).is_err());
        tmp = options;
        tmp["chains"] = QJsonArray{"AAPL260231C00250000"};
        QVERIFY(prepare(Action::CreateOptions, {}, tmp).is_err());
        tmp = options;
        tmp["chains"] = QJsonArray{"AAPL261218C00250000", "SPY261218P00500000"};
        QVERIFY(prepare(Action::ReplaceOptions, id, tmp).is_ok());
    }

    void alert_dsl_and_config_exclusive() {
        QJsonObject dsl{{"name", "Ticker flow"},
                        {"noti_type", "flow_alerts"},
                        {"input", "where calls and volume > 100"},
                        {"status", "paused"}};
        QVERIFY(prepare(Action::Alert, {}, dsl).is_ok());
        auto both = dsl;
        both["config"] = QJsonObject{};
        QVERIFY(prepare(Action::Alert, {}, both).is_err());
        dsl.remove("input");
        QVERIFY(prepare(Action::Alert, {}, dsl).is_err());
        dsl["config"] = QJsonArray{};
        QVERIFY(prepare(Action::Alert, {}, dsl).is_err());
        auto bad = alert;
        bad["url"] = "https://invalid.example";
        QVERIFY(prepare(Action::Alert, {}, bad).is_err());
        bad = alert;
        bad["status"] = "undefined";
        QVERIFY(prepare(Action::Alert, {}, bad).is_err());
        bad = alert;
        bad["id"] = id;
        QVERIFY(prepare(Action::Alert, {}, bad).is_err());
        QVERIFY(prepare(Action::Alert, "?x", alert).is_err());
    }
};
QTEST_GUILESS_MAIN(TestUnusualWhalesAccounts)
#include "tst_unusual_whales_accounts.moc"
