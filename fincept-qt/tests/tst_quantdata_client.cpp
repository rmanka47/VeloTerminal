#include "services/quant_data/QuantDataAnalytics.h"
#include "services/quant_data/QuantDataClient.h"
#include "services/quant_data/QuantDataFlow.h"
#include "storage/secure/SecureStorage.h"

#include <QBuffer>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSignalSpy>
#include <QtTest>

using namespace fincept;
using services::QuantDataClient;

namespace {

class MemorySecrets final : public ISecretBackend {
    QHash<QString, QString> values_;

  public:
    SecretRead read(const QString& key) override {
        return values_.contains(key) ? SecretRead::found_value(values_.value(key)) : SecretRead::not_found();
    }
    Result<void> write(const QString& key, const QString& value) override {
        values_.insert(key, value);
        return Result<void>::ok();
    }
    Result<void> erase(const QString& key) override {
        values_.remove(key);
        return Result<void>::ok();
    }
    Result<void> erase_all() override {
        values_.clear();
        return Result<void>::ok();
    }
};

class LocalReply final : public QNetworkReply {
    QBuffer body_;

  public:
    LocalReply(const QNetworkRequest& request, QObject* parent) : QNetworkReply(parent) {
        setRequest(request);
        setUrl(request.url());
        open(QIODevice::ReadOnly | QIODevice::Unbuffered);
    }
    void complete(int status, const QByteArray& data) {
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute, status);
        if (status == 302)
            setAttribute(QNetworkRequest::RedirectionTargetAttribute, QUrl("https://other.invalid"));
        body_.setData(data);
        body_.open(QIODevice::ReadOnly);
        emit readyRead();
        setFinished(true);
        emit finished();
    }
    void abort() override {
        setError(OperationCanceledError, "Cancelled");
        setFinished(true);
        emit finished();
    }
    qint64 bytesAvailable() const override { return body_.bytesAvailable() + QNetworkReply::bytesAvailable(); }

  protected:
    qint64 readData(char* data, qint64 size) override { return body_.read(data, size); }
};

class RecordingNetwork final : public QNetworkAccessManager {
  public:
    int calls = 0;
    Operation operation = UnknownOperation;
    QNetworkRequest request;
    QByteArray body;
    LocalReply* reply = nullptr;

  protected:
    QNetworkReply* createRequest(Operation op, const QNetworkRequest& req, QIODevice* data) override {
        ++calls;
        operation = op;
        request = req;
        body = data ? data->readAll() : QByteArray{};
        reply = new LocalReply(req, this);
        return reply;
    }
};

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
    }

    void authenticated_request_and_error_redaction() {
        RecordingNetwork network;
        QuantDataClient client(network);
        const QByteArray fakeKey = "fixture-only-quantdata-key";
        QVERIFY(client.save_api_key(QString::fromLatin1(fakeKey)).is_ok());
        QSignalSpy failure(&client, &QuantDataClient::request_failed);
        QSignalSpy success(&client, &QuantDataClient::response_received);
        const auto query = valid_query();
        const QJsonArray cursor{"1747137612000", "print-007"};
        client.fetch(query, cursor);
        QCOMPARE(network.calls, 1);
        QCOMPARE(network.operation, QNetworkAccessManager::PostOperation);
        QCOMPARE(network.request.url(), QUrl("https://api.quantdata.us/v1/options/tool/order-flow/consolidated"));
        QCOMPARE(network.request.rawHeader("Authorization"), "Bearer " + fakeKey);
        QCOMPARE(network.request.attribute(QNetworkRequest::RedirectPolicyAttribute).toInt(),
                 int(QNetworkRequest::ManualRedirectPolicy));
        QCOMPARE(QJsonDocument::fromJson(network.body).object(), quantdata::request_body(query, cursor));
        QVERIFY(!network.body.contains(fakeKey));
        network.reply->complete(401, "{\"message\":\"echoed-" + fakeKey + "\"}");
        QTRY_COMPARE(failure.size(), 1);
        const auto message = failure.first().at(0).toString();
        QVERIFY(!message.isEmpty() && !message.contains(QString::fromLatin1(fakeKey)));
        QCOMPARE(success.size(), 0);

        client.fetch(query);
        network.reply->complete(302, "redirected");
        QTRY_COMPARE(failure.size(), 2);
        QCOMPARE(network.calls, 2);
        QCOMPARE(success.size(), 0);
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
        QCOMPARE(network.operation, QNetworkAccessManager::PostOperation);
        QCOMPARE(network.request.url(), quantdata::analytics_endpoint(quantdata::AnalyticsKind::Gamma));
        QCOMPARE(network.request.rawHeader("Authorization"), "Bearer " + key);
        QCOMPARE(network.request.attribute(QNetworkRequest::RedirectPolicyAttribute).toInt(),
                 int(QNetworkRequest::ManualRedirectPolicy));
        QCOMPARE(QJsonDocument::fromJson(network.body).object(),
                 quantdata::analytics_request_body(quantdata::AnalyticsKind::Gamma, query));
        QVERIFY(!network.body.contains(key));
        network.reply->complete(403, "{\"message\":\"echoed-" + key + "\"}");
        QTRY_COMPARE(failure.size(), 2);
        QVERIFY(!failure.last().at(0).toString().contains(QString::fromLatin1(key)));
        QCOMPARE(analytics.size(), 0);

        client.fetch_analytics(quantdata::AnalyticsKind::Nodes, query);
        QCOMPARE(network.calls, 2);
        client.fetch_analytics(quantdata::AnalyticsKind::Drift, query);
        QCOMPARE(network.calls, 3);
        QCOMPARE(network.request.url(), quantdata::analytics_endpoint(quantdata::AnalyticsKind::Drift));
        network.reply->complete(200, R"({"data":{"1778680800000":{"netCallPremium":25,"netPutPremium":-10}}})");
        QTRY_COMPARE(analytics.size(), 1);
        const auto page = analytics.first().at(0).value<quantdata::AnalyticsPage>();
        QVERIFY2(page.error.isEmpty(), qPrintable(page.error));
        QCOMPARE(page.drift.size(), 1);
        QCOMPARE(page.drift.front().calls, 25.);
        QCOMPARE(page.drift.front().puts, -10.);
        QCOMPARE(failure.size(), 2);
        QCOMPARE(tape.size(), 0);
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
        network.reply->complete(200, R"({"data":[],"nextSearchAfter":null})");
        QTRY_COMPARE(success.size(), 1);
        QCOMPARE(failure.size(), 0);
        QVERIFY(success.first().at(0).toJsonObject().value("data").isArray());
    }
};

QTEST_GUILESS_MAIN(TestQuantDataClient)
#include "tst_quantdata_client.moc"
