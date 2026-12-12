// Exercise real Qt controls and the real REST adapter with an in-memory reply transport.
#include "UnusualWhalesTestTransport.h"
#include "core/events/EventBus.h"
#include "screens/options_flow/MarketDataConnections.h"
#include "services/quant_data/QuantDataClient.h"

#include <QComboBox>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalSpy>
#include <QSpinBox>
#include <QTableWidget>
#include <QUrlQuery>
#include <QtTest>

using namespace fincept;
using namespace test::uw;

std::unique_ptr<ISecretBackend> fincept::make_default_secret_backend() {
    return std::make_unique<MemorySecrets>();
}

class TestMarketDataConnections : public QObject {
    Q_OBJECT
  private slots:
    void init() { SecureStorage::instance().set_backend_for_testing(std::make_unique<MemorySecrets>()); }
    void navigation_and_training_do_not_contact_a_provider() {
        RecordingNetwork transport;
        screens::MarketDataConnections screen(nullptr, &transport);
        screen.open(marketdesk::Feature::Chain, "BWXT");
        auto* fetch = screen.findChild<QPushButton*>("marketDataFetch");
        auto* test = screen.findChild<QPushButton*>("marketDataCheck");
        auto* review = screen.findChild<QPushButton*>("marketDataOrderPreview");
        auto* rows = screen.findChild<QTableWidget*>("marketDataRows");
        auto* checks = screen.findChild<QTableWidget*>("marketDataCapabilities");
        QVERIFY(fetch && test && review && rows && checks);
        QVERIFY(!test->isEnabled());
        QCOMPARE(rows->rowCount(), 0);
        fetch->click();
        QCOMPARE(rows->rowCount(), 6);
        QCOMPARE(checks->item(1, 1)->text(), "UNVERIFIED");
        QVERIFY(screen.findChild<QLabel*>("marketDataProvenance")->text().startsWith("SAMPLE"));
        QSignalSpy navigate(&EventBus::instance(), &EventBus::eventPublished);
        review->click();
        QCOMPARE(navigate.size(), 1);
        const auto args = navigate.first()[1].toMap();
        QCOMPARE(args["screen_id"].toString(), "investment_desk");
        QCOMPARE(args["section"].toString(), "paper_order");
        QCOMPARE(args["focus"].toString(), rows->item(0, 0)->text());
        QCOMPARE(args.size(), 4); // Navigation metadata and identifier only.
        screen.set_source(true, false);
        QCOMPARE(rows->rowCount(), 0);
        QVERIFY(!review->isEnabled());
        QVERIFY(!fetch->isEnabled());
        QCOMPARE(transport.calls, 0);
    }
    void training_chain_filters_and_paper_route() {
        RecordingNetwork transport;
        screens::MarketDataConnections screen(nullptr, &transport);
        auto* fetch = screen.findChild<QPushButton*>("marketDataFetch");
        auto* rows = screen.findChild<QTableWidget*>("marketDataRows");
        auto* right = screen.findChild<QComboBox*>("marketDataRight");
        auto* expiry = screen.findChild<QLineEdit*>("marketDataExpiry");
        auto* details = screen.findChild<QLabel*>("marketDataDetails");
        QVERIFY(fetch && rows && right && expiry && details);
        for (const auto& symbol : {"SPY", "BWXT", "GEV", "SMR", "OKLO"}) {
            screen.open(marketdesk::Feature::Chain, symbol);
            right->setCurrentIndex(0);
            expiry->clear();
            fetch->click();
            QCOMPARE(rows->rowCount(), 6);
            for (int i = 0; i < 6; ++i) {
                rows->selectRow(i);
                QVERIFY(marketdesk::valid_contract(rows->item(i, 0)->text(), symbol));
                QVERIFY(details->text().contains(symbol));
                QVERIFY(details->text().contains("2027-01-15"));
                QVERIFY(details->text().contains("Spread $0.10"));
            }
            right->setCurrentIndex(2);
            expiry->setText("2027-01-15");
            fetch->click();
            QCOMPARE(rows->rowCount(), 3);
            QCOMPARE(rows->item(0, 2)->text(), "Put");
            expiry->setText("2027-01-16");
            fetch->click();
            QCOMPARE(rows->rowCount(), 0);
            QVERIFY(details->text().isEmpty());
        }
        QCOMPARE(transport.calls, 0);
    }
    void permission_matrix_and_failed_live_refresh_never_invent_quotes() {
        RecordingNetwork transport;
        services::QuantDataClient credentials(transport);
        QVERIFY(credentials.save_api_key("fixture-panel-access").is_ok());
        screens::MarketDataConnections screen(nullptr, &transport);
        screen.set_source(true, true);
        screen.open(marketdesk::Feature::Chain, "SPY");
        auto* test = screen.findChild<QPushButton*>("marketDataCheck");
        auto* fetch = screen.findChild<QPushButton*>("marketDataFetch");
        auto* checks = screen.findChild<QTableWidget*>("marketDataCapabilities");
        auto* rows = screen.findChild<QTableWidget*>("marketDataRows");
        test->click();
        QCOMPARE(transport.calls, 1);
        QCOMPARE(transport.request.url().path(), "/api/option-trades/flow-alerts");
        QCOMPARE(QUrlQuery(transport.request.url()).queryItemValue("ticker_symbol"), "SPY");
        transport.reply->complete(403, "{}");
        QCOMPARE(transport.calls, 2);
        QCOMPARE(transport.request.url().path(), "/api/stock/SPY/option-contracts");
        transport.reply->complete(200, QJsonDocument(marketdesk::fixture(marketdesk::Feature::Chain, "SPY")).toJson());
        QCOMPARE(transport.calls, 3);
        QCOMPARE(transport.request.url().path(), "/api/stock/SPY/spot-exposures/strike");
        transport.reply->complete(200, R"({"data":[]})");
        QCOMPARE(checks->item(0, 1)->text(), "FAIL");
        QCOMPARE(checks->item(1, 1)->text(), "PASS");
        QCOMPARE(checks->item(2, 1)->text(), "UNVERIFIED");
        QCOMPARE(rows->rowCount(), 6);
        QVERIFY(screen.findChild<QLabel*>("marketDataProvenance")->text().startsWith("STALE"));
        fetch->click();
        QCOMPARE(rows->rowCount(), 0);
        transport.reply->complete(401, "{}");
        QCOMPARE(checks->item(1, 1)->text(), "FAIL");
        QCOMPARE(rows->rowCount(), 0);
        QVERIFY(!screen.findChild<QPushButton*>("marketDataOrderPreview")->isEnabled());
        test->click();
        QCOMPARE(transport.calls, 5);
        transport.reply->complete(429, "{}");
        QCOMPARE(transport.calls, 5);
        QCOMPARE(checks->item(1, 1)->text(), "UNVERIFIED");
        fetch->click();
        QCOMPARE(transport.calls, 5);
    }
};
QTEST_MAIN(TestMarketDataConnections)
#include "tst_market_data_connections.moc"
