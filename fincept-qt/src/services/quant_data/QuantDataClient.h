#pragma once

#include "core/result/Result.h"
#include "services/quant_data/QuantDataAnalytics.h"
#include "services/quant_data/QuantDataFlow.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QString>

#include <functional>
#include <memory>

class QNetworkAccessManager;
class QNetworkReply;

namespace fincept::uwaccount {
class Request;
}

namespace fincept::services {

/// One outstanding request per consumer. Construction and key changes make no network requests.
class QuantDataClient : public QObject {
    Q_OBJECT
  public:
    explicit QuantDataClient(QObject* parent = nullptr);
    /// The supplied transport must outlive the client.
    explicit QuantDataClient(QNetworkAccessManager& network, QObject* parent = nullptr);
    ~QuantDataClient() override;

    static QString credential_name() { return QStringLiteral("unusual_whales/api_key"); }
    Result<bool> has_api_key() const;
    Result<void> save_api_key(const QString& key);
    Result<void> remove_api_key();

    void fetch(const quantdata::FlowQuery& query, const QJsonArray& cursor = {});
    void fetch_analytics(quantdata::AnalyticsKind kind, const quantdata::AnalyticsQuery& query);
    /// GET a URL built by the read-only research or futures catalog.
    void fetch_research(const QUrl& url);
    /// HTTP status of the current response, or zero for a local/transport failure.
    int last_http_status() const { return last_http_status_; }
    /// An opaque handle binding a single UI review to the active credential and storage generation.
    Result<QByteArray> account_credential_stamp() const;
    void submit_account(const uwaccount::Request& request, const QByteArray& expected_stamp);
    void cancel();

  signals:
    void response_received(const fincept::quantdata::FlowPage& page);
    void research_received(const QJsonObject& payload);
    void account_received(const QJsonObject& payload);
    void analytics_received(const fincept::quantdata::AnalyticsPage& page);
    void request_failed(const QString& message);

  private:
    struct AnalyticsBatch;
    enum class ReplyShape { Object, Research, Account };
    void send_json(const QUrl& url, std::function<void(const QJsonObject&, qsizetype)> receive,
                   ReplyShape shape = ReplyShape::Object, const QByteArray& method = "GET",
                   const QJsonObject& body = {}, const QByteArray& expected_stamp = {});
    void fetch_analytics_page(const std::shared_ptr<AnalyticsBatch>& batch);

    QNetworkAccessManager* network_;
    QPointer<QNetworkReply> active_;
    int last_http_status_ = 0;
};

} // namespace fincept::services
