#include "UnusualWhalesTestTransport.h"
#include "services/quant_data/QuantDataAnalytics.h"
#include "services/quant_data/QuantDataClient.h"
#include "services/quant_data/QuantDataFlow.h"
#include "services/unusual_whales/MarketDataSnapshot.h"
#include "services/unusual_whales/UnusualWhalesAccountActions.h"
#include "storage/secure/SecureStorage.h"

#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSignalSpy>
#include <QUrlQuery>
#include <QtTest>

using namespace fincept;
using namespace fincept::test::uw;
using services::QuantDataClient;

namespace {

quantdata::FlowQuery valid_query() {
    quantdata::FlowQuery query;
    query.session_date = QDate(2026, 5, 13);
    query.ticker = "AAPL";
    return query;
}

} // namespace

std::unique_ptr<ISecretBackend> fincept::make_default_secret_backend() {
    return std::make_unique<MemorySecrets>();
}

class TestQuantDataClient : public QObject {
    Q_OBJECT

  private slots:
    void init() { SecureStorage::instance().set_backend_for_testing(std::make_unique<MemorySecrets>()); }

    void missing_invalid_and_removed_key() {
        RecordingNetwork network;
        QuantDataClient client(network);
        QSignalSpy failure(&client, &QuantDataClient::request_failed);
        // Upgrading a profile must never migrate, use or overwrite the other provider's credential.
        auto& store = SecureStorage::instance();
        QVERIFY(store.store_verified("quant_data/api_key", "other-provider-fixture").is_ok());
        QCOMPARE(QuantDataClient::credential_name(), QString("unusual_whales/api_key"));
        QVERIFY(!client.has_api_key().value());
        client.fetch(valid_query());
        QTRY_COMPARE(failure.size(), 1);
        QCOMPARE(network.calls, 0);
        QVERIFY(client.save_api_key("contains\r\nnew-header").is_err());
        QVERIFY(client.save_api_key("fixture-only").is_ok());
        QVERIFY(client.has_api_key().value());
        QVERIFY(client.remove_api_key().is_ok());
        QVERIFY(!client.has_api_key().value());
        client.fetch(valid_query());
        QTRY_COMPARE(failure.size(), 2);
        QCOMPARE(network.calls, 0);
        QCOMPARE(store.read("quant_data/api_key").value, QString("other-provider-fixture"));
    }

    void authenticated_request_and_error_redaction() {
        RecordingNetwork network;
        QuantDataClient client(network);
        const QByteArray fakeKey = "fixture-only-whales-key";
        QVERIFY(client.save_api_key(QString::fromLatin1(fakeKey)).is_ok());
        QSignalSpy failure(&client, &QuantDataClient::request_failed);
        QSignalSpy success(&client, &QuantDataClient::response_received);
        const auto query = valid_query();
        client.fetch(query);
        QCOMPARE(network.calls, 1);
        QCOMPARE(network.operation, QNetworkAccessManager::GetOperation);
        QCOMPARE(network.request.url(), quantdata::flow_endpoint(query));
        QCOMPARE(network.request.rawHeader("Authorization"), "Bearer " + fakeKey);
        QCOMPARE(network.request.attribute(QNetworkRequest::RedirectPolicyAttribute).toInt(),
                 int(QNetworkRequest::ManualRedirectPolicy));
        QVERIFY(network.body.isEmpty());
        QVERIFY(!network.request.url().toEncoded().contains(fakeKey));
        QVERIFY(!network.body.contains(fakeKey));
        network.reply->complete(401, "{\"message\":\"echoed-" + fakeKey + "\"}");
        QTRY_COMPARE(failure.size(), 1);
        QCOMPARE(client.last_http_status(), 401);
        const auto message = failure.first().at(0).toString();
        QVERIFY(!message.isEmpty() && !message.contains(QString::fromLatin1(fakeKey)));
        QCOMPARE(success.size(), 0);

        client.fetch(query);
        QCOMPARE(client.last_http_status(), 0);
        network.reply->complete(302, "redirected");
        QTRY_COMPARE(failure.size(), 2);
        QCOMPARE(network.calls, 2);
        QCOMPARE(success.size(), 0);
    }

    void connection_checks_preserve_quote_clocks_and_freshness() {
        using namespace marketdesk;
        const auto now = instant("2026-01-14T15:00:00Z");
        for (auto f : {Feature::Flow, Feature::Chain, Feature::Gamma}) {
            auto sample = inspect(f, "SPY", fixture(f, "SPY"), now, true);
            QCOMPARE(sample.check, QString("UNVERIFIED"));
            QVERIFY(!sample.rows.isEmpty());
            QCOMPARE(freshness(true, sample.latest, now, true), QString("SAMPLE"));
            auto endpoint_empty = inspect(f, "SPY", {{"data", QJsonArray{}}}, now, false);
            QCOMPARE(endpoint_empty.check, QString("UNVERIFIED"));
            QCOMPARE(inspect(f, "SPY", {}, now, false).check, QString("FAIL"));
        }
        auto chain = fixture(Feature::Chain, "SPY")["data"].toArray()[0].toObject();
        chain.remove("quote_timestamp");
        chain["last_tape_time"] = "2026-01-14T15:00:00Z";
        auto inspect_chain = [&] { return inspect(Feature::Chain, "SPY", {{"data", QJsonArray{chain}}}, now, false); };
        auto snapshot = inspect_chain();
        QCOMPARE(snapshot.check, QString("PASS"));
        QVERIFY(snapshot.any_unstamped && !snapshot.latest.isValid());
        QCOMPARE(freshness(false, snapshot.latest, now, true), QString("STALE"));
        chain["quote_timestamp"] = "2026-01-14T09:59:58-05:00";
        snapshot = inspect_chain();
        QCOMPARE(freshness(false, snapshot.latest, now, true), QString("LIVE"));
        QCOMPARE(freshness(false, snapshot.latest, now, false), QString("DELAYED"));
        QCOMPARE(freshness(false, snapshot.latest, now.addSecs(61), true), QString("STALE"));
        chain["quote_timestamp"] = "2026-01-14T15:01:00Z";
        QVERIFY(inspect_chain().any_unstamped);
        QVERIFY(!instant("2026-01-14T09:55:00").isValid());
        chain["nbbo_bid"] = 8.0;
        QCOMPARE(inspect_chain().check, QString("FAIL"));
        chain.remove("nbbo_bid");
        QCOMPARE(inspect_chain().check, QString("FAIL"));
        chain["nbbo_bid"] = 1.1;
        chain["option_symbol"] = "QQQ260116C00100000";
        QCOMPARE(inspect_chain().check, QString("FAIL"));
    }

    void rate_limit_shared_across_views_and_token_replacement() {
        RecordingNetwork net;
        QuantDataClient a(net), b(net);
        QVERIFY(a.save_api_key("fixture-throttle").is_ok());
        QSignalSpy failed(&b, &QuantDataClient::request_failed);
        auto url = QUrl("https://api.unusualwhales.com/api/stock/SPY/option-contracts");
        a.fetch_research(url);
        QCOMPARE(net.calls, 1);
        net.reply->set_retry_after("120");
        net.reply->complete(429, R"({"error":"quota"})");
        QCOMPARE(a.last_http_status(), 429);
        b.fetch_research(url);
        QCOMPARE(b.last_http_status(), 429);
        QCOMPARE(net.calls, 1);
        QCOMPARE(failed.size(), 1);
        QVERIFY(failed.first().first().toString().contains("Retry after"));
        QVERIFY(b.save_api_key("fixture-other-permissions").is_ok());
        b.fetch_research(url);
        QCOMPARE(net.calls, 2);
        net.reply->complete(403, "{}");
        QCOMPARE(b.last_http_status(), 403);
        b.fetch_research(url);
        net.reply->complete(401, "{}");
        QCOMPARE(b.last_http_status(), 401);
    }

    void authenticated_analytics_and_request_isolation() {
        RecordingNetwork network;
        QuantDataClient client(network);
        QSignalSpy failure(&client, &QuantDataClient::request_failed);
        QSignalSpy analytics(&client, &QuantDataClient::analytics_received);
        QSignalSpy tape(&client, &QuantDataClient::response_received);
        quantdata::AnalyticsQuery query;
        query.ticker = "SPX";
        query.session_date = QDate(2026, 5, 13);

        client.fetch_analytics(quantdata::AnalyticsKind::Gamma, query);
        QTRY_COMPARE(failure.size(), 1);
        QCOMPARE(network.calls, 0);
        const QByteArray key = "fixture-only-analytics";
        QVERIFY(client.save_api_key(QString::fromLatin1(key)).is_ok());

        client.fetch_analytics(quantdata::AnalyticsKind::Gamma, query);
        QCOMPARE(network.calls, 1);
        QCOMPARE(network.operation, QNetworkAccessManager::GetOperation);
        QCOMPARE(network.request.url(), quantdata::analytics_endpoint(quantdata::AnalyticsKind::Gamma, query));
        QCOMPARE(network.request.rawHeader("Authorization"), "Bearer " + key);
        QCOMPARE(network.request.attribute(QNetworkRequest::RedirectPolicyAttribute).toInt(),
                 int(QNetworkRequest::ManualRedirectPolicy));
        QVERIFY(network.body.isEmpty());
        QVERIFY(!network.body.contains(key));
        network.reply->complete(403, "{\"message\":\"echoed-" + key + "\"}");
        QTRY_COMPARE(failure.size(), 2);
        QVERIFY(!failure.last().at(0).toString().contains(QString::fromLatin1(key)));
        QCOMPARE(analytics.size(), 0);

        query.expiration = QDate(2026, 5, 15);
        client.fetch_analytics(quantdata::AnalyticsKind::Nodes, query);
        QCOMPARE(network.calls, 2);
        query.expiration = {};
        client.fetch_analytics(quantdata::AnalyticsKind::Drift, query);
        QCOMPARE(network.calls, 3);
        QCOMPARE(network.request.url(), quantdata::analytics_endpoint(quantdata::AnalyticsKind::Drift, query));
        network.reply->complete(
            200, R"({"data":[{"tape_time":"2026-05-13T14:00:00Z","net_call_premium":"25","net_put_premium":"-10"}]})");
        QTRY_COMPARE(analytics.size(), 1);
        const auto page = analytics.first().at(0).value<quantdata::AnalyticsPage>();
        QVERIFY2(page.error.isEmpty(), qPrintable(page.error));
        QCOMPARE(page.drift.size(), 1);
        QCOMPARE(page.drift.front().calls, 25.);
        QCOMPARE(page.drift.front().puts, -10.);
        QCOMPARE(failure.size(), 2);
        QCOMPARE(tape.size(), 0);
    }

    void aggregate_exposure_pages_or_discard_batch() {
        using namespace quantdata;
        RecordingNetwork network;
        QuantDataClient client(network);
        QVERIFY(client.save_api_key("fixture-exposure-pages").is_ok());
        QSignalSpy failure(&client, &QuantDataClient::request_failed);
        QSignalSpy analytics(&client, &QuantDataClient::analytics_received);
        const AnalyticsQuery query{"SPY", QDate(2026, 5, 13), {}};
        const QByteArray first = R"({"data":[{"strike":"600","call_gamma_oi":"150","put_gamma_oi":"-75"}]})";
        const QByteArray second = R"({"data":[{"strike":"601","call_gamma_oi":"210","put_gamma_oi":"-25"}]})";
        client.fetch_analytics(AnalyticsKind::Gamma, query);
        QCOMPARE(QUrlQuery(network.request.url()).queryItemValue("page"), QString("0"));
        network.reply->complete(200, first);
        QCOMPARE(QUrlQuery(network.request.url()).queryItemValue("page"), QString("1"));
        network.reply->complete(200, second);
        QCOMPARE(QUrlQuery(network.request.url()).queryItemValue("page"), QString("2"));
        QCOMPARE(analytics.size(), 0);
        network.reply->complete(200, R"({"data":[]})");
        QCOMPARE(analytics.size(), 1);
        QCOMPARE(analytics.last().first().value<AnalyticsPage>().strikes.size(), 2);
        client.fetch_analytics(AnalyticsKind::Gamma, query);
        network.reply->complete(200, first);
        network.reply->complete(200, first);
        QCOMPARE(failure.size(), 1);
        QCOMPARE(analytics.size(), 1);
        client.fetch_analytics(AnalyticsKind::Gamma, query);
        network.reply->complete(200, first);
        network.reply->complete(429, "body with fake credential");
        QCOMPARE(failure.size(), 2);
        QCOMPARE(analytics.size(), 1);
    }

    void research_origin_and_key_changes() {
        RecordingNetwork network;
        QuantDataClient client(network);
        QVERIFY(client.save_api_key("fixture-only").is_ok());
        QSignalSpy failure(&client, &QuantDataClient::request_failed);
        QSignalSpy data(&client, &QuantDataClient::research_received);
        const QString base = "https://api.unusualwhales.com";
        const QList<QString> invalid{"http://api.unusualwhales.com/api/foo",
                                     base + ":444/api/foo",
                                     base + "/api/../foo",
                                     "https://api.unusualwhales.com.example/api/foo",
                                     "https://evil@api.unusualwhales.com/api/foo",
                                     base + "/api/foo#section",
                                     base + "/api/%2e%2e/other",
                                     base + "/docs",
                                     "https://api.quantdata.us/api/foo"};
        for (const auto& url : invalid)
            client.fetch_research(QUrl(url));
        QCOMPARE(network.calls, 0);
        QCOMPARE(failure.size(), invalid.size());
        const QUrl valid(base + "/api/market/market-tide");
        client.fetch_research(valid);
        QCOMPARE(network.calls, 1);
        QuantDataClient another(network);
        QVERIFY(another.save_api_key("replaced-fixture").is_ok());
        network.reply->complete(200, R"({"data":[]})");
        QCOMPARE(data.size(), 0);
        QCOMPARE(failure.size(), invalid.size() + 1);
        client.fetch_research(valid);
        network.reply->complete(200, R"({"data":[{"alpha":2}]})");
        QCOMPARE(data.size(), 1);
        QCOMPARE(data.last().first().toJsonObject().value("data").toArray().size(), 1);
        client.fetch_research(valid);
        network.reply->complete(200, R"([{"strike":"600"}])");
        QCOMPARE(data.size(), 2);
        QCOMPARE(
            data.last().first().toJsonObject().value("data").toArray().first().toObject().value("strike").toString(),
            QString("600"));
        client.fetch(valid_query());
        network.reply->complete(200, R"([{"ticker":"SPY"}])");
        QCOMPARE(failure.size(), invalid.size() + 2);
    }

    void account_writes_use_only_prepared_methods_and_emit_separate_ack() {
        using uwaccount::Action;
        RecordingNetwork net;
        QuantDataClient client(net);
        QVERIFY(client.save_api_key("fixture-uw").is_ok());
        QSignalSpy ack(&client, &QuantDataClient::account_received), fail(&client, &QuantDataClient::request_failed);
        QSignalSpy research(&client, &QuantDataClient::research_received);
        const auto approved = client.account_credential_stamp();
        QVERIFY(approved.is_ok());
        const QString id = "acf62eab-97d3-4475-847b-c5603f1fbdf5";
        const QJsonObject list{{"name", "Fixture"}, {"tickers", QJsonArray{"SPY"}}};
        const auto create = uwaccount::prepare(Action::CreateStocks, {}, list);
        const auto replace = uwaccount::prepare(Action::ReplaceStocks, id, list);
        const auto remove = uwaccount::prepare(Action::DeleteStocks, id, {});
        QVERIFY(create.is_ok() && replace.is_ok() && remove.is_ok());
        client.submit_account(create.value(), approved.value());
        QCOMPARE(net.operation, QNetworkAccessManager::PostOperation);
        QCOMPARE(net.request.url().path(), QString("/api/watchlists/stocks"));
        QCOMPARE(net.request.rawHeader("Authorization"), QByteArray("Bearer fixture-uw"));
        QCOMPARE(QJsonDocument::fromJson(net.body).object(), create.value().body());
        net.reply->complete(200, R"({"data":{"name":"Fixture"}})");
        QCOMPARE(ack.size(), 1);
        client.submit_account(replace.value(), approved.value());
        QCOMPARE(net.operation, QNetworkAccessManager::PutOperation);
        QCOMPARE(net.request.url().path(), QString("/api/watchlists/stocks/") + id);
        net.reply->complete(403, "fixture-uw");
        QCOMPARE(fail.size(), 1);
        QVERIFY(!fail.last().first().toString().contains("fixture-uw"));
        QCOMPARE(ack.size(), 1);
        client.submit_account(remove.value(), approved.value());
        QCOMPARE(net.operation, QNetworkAccessManager::DeleteOperation);
        QVERIFY(net.body.isEmpty());
        net.reply->complete(204, {});
        QCOMPARE(ack.size(), 2);
        QVERIFY(ack.last().first().toJsonObject().isEmpty());
        client.submit_account(create.value(), approved.value());
        net.reply->complete(302, {});
        QCOMPARE(fail.size(), 2);
        QCOMPARE(net.calls, 4);
        QCOMPARE(research.size(), 0);
    }

    void account_confirmation_is_bound_to_the_actual_outgoing_credential() {
        RecordingNetwork net;
        QuantDataClient client(net), other_window(net);
        QSignalSpy failure(&client, &QuantDataClient::request_failed);
        const auto prepared = uwaccount::prepare(uwaccount::Action::CreateStocks, {},
                                                 {{"name", "Reviewed"}, {"tickers", QJsonArray{"SPY"}}});
        QVERIFY(prepared.is_ok());
        QVERIFY(client.account_credential_stamp().is_err());
        QVERIFY(client.save_api_key("first-account-token").is_ok());
        const auto first = client.account_credential_stamp();
        QVERIFY(first.is_ok());
        QCOMPARE(first.value().size(), 32);
        client.submit_account(prepared.value(), {});
        QVERIFY(other_window.save_api_key("other-account-token").is_ok());
        client.submit_account(prepared.value(), first.value());
        QVERIFY(other_window.remove_api_key().is_ok());
        client.submit_account(prepared.value(), first.value());
        QVERIFY(other_window.save_api_key("first-account-token").is_ok());
        client.submit_account(prepared.value(), first.value());
        QCOMPARE(net.calls, 0);
        QCOMPARE(failure.size(), 4);
        for (const auto& item : failure) {
            const auto msg = item.first().toString();
            QVERIFY(msg.contains("Review"));
            QVERIFY(!msg.contains("first-account-token") && !msg.contains("other-account-token"));
        }
        const auto reviewed = client.account_credential_stamp();
        QVERIFY(reviewed.is_ok() && reviewed.value() != first.value());
        client.submit_account(prepared.value(), reviewed.value());
        QCOMPARE(net.calls, 1);
        QCOMPARE(net.request.rawHeader("Authorization"), QByteArray("Bearer first-account-token"));
    }

    void cancel_and_reuse() {
        RecordingNetwork network;
        QuantDataClient client(network);
        QVERIFY(client.save_api_key("fixture-only").is_ok());
        QSignalSpy failure(&client, &QuantDataClient::request_failed);
        QSignalSpy success(&client, &QuantDataClient::response_received);
        client.fetch(valid_query());
        QCOMPARE(network.calls, 1);
        client.cancel();
        QCOMPARE(failure.size(), 0);
        QCOMPARE(success.size(), 0);
        client.fetch(valid_query());
        QCOMPARE(network.calls, 2);
        network.reply->complete(200, R"({"data":[]})");
        QTRY_COMPARE(success.size(), 1);
        QCOMPARE(failure.size(), 0);
        QVERIFY(success.first().at(0).value<quantdata::FlowPage>().trades.isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestQuantDataClient)
#include "tst_quantdata_client.moc"
