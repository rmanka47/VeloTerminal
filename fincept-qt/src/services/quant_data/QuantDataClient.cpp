#include "services/quant_data/QuantDataClient.h"

#include "services/quant_data/QuantDataFlow.h"
#include "storage/secure/SecureStorage.h"

#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>

#include <utility>

namespace fincept::services {
namespace {

const QString kCredentialName = QStringLiteral("quant_data/api_key");
constexpr qint64 kResponseLimit = 8 * 1024 * 1024;
constexpr int kRequestDeadlineMs = 30000;

bool valid_key(const QString& value) {
    if (value.isEmpty() || value.size() > 4096)
        return false;
    for (const QChar c : value) {
        if (c.unicode() < 0x21 || c.unicode() > 0x7e)
            return false;
    }
    return true;
}

QString response_error(const QNetworkReply* reply) {
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status == 401)
        return QuantDataClient::tr("Quant Data rejected the API key. Check the saved key.");
    if (status == 403)
        return QuantDataClient::tr("Quant Data denied access. Check that the key belongs to an active Quant Data API "
                                   "subscription with a signed OPRA market-data agreement.");
    if (status == 422)
        return QuantDataClient::tr("Quant Data could not fulfill this query. Check the session date and filters.");
    if (status == 429)
        return QuantDataClient::tr("Quant Data's rate limit was reached. Try again later.");
    if (status >= 300 && status < 400)
        return QuantDataClient::tr("Quant Data redirected the request. The redirect was blocked.");
    if (status >= 400)
        return QuantDataClient::tr("Quant Data returned HTTP %1.").arg(status);
    if (reply->error() == QNetworkReply::TimeoutError)
        return QuantDataClient::tr("The Quant Data request timed out.");
    if (reply->error() == QNetworkReply::SslHandshakeFailedError)
        return QuantDataClient::tr("The secure connection to Quant Data failed.");
    if (reply->error() != QNetworkReply::NoError || status < 200)
        return QuantDataClient::tr("Could not complete the connection to Quant Data.");
    return {};
}

} // namespace

QuantDataClient::QuantDataClient(QObject* parent) : QObject(parent), network_(new QNetworkAccessManager(this)) {}

QuantDataClient::QuantDataClient(QNetworkAccessManager& network, QObject* parent)
    : QObject(parent), network_(&network) {}

QuantDataClient::~QuantDataClient() {
    cancel();
}

Result<bool> QuantDataClient::has_api_key() const {
    const auto stored = SecureStorage::instance().read(kCredentialName);
    if (stored.failed())
        return Result<bool>::err(stored.reason().toStdString());
    return Result<bool>::ok(stored.found());
}

Result<void> QuantDataClient::save_api_key(const QString& key) {
    const QString value = key.trimmed();
    if (!valid_key(value))
        return Result<void>::err(
            tr("Enter the Quant Data API key without a Bearer prefix, spaces, or line breaks.").toStdString());
    auto& store = SecureStorage::instance();
    const auto existing = store.read(kCredentialName);
    if (existing.failed())
        return Result<void>::err(existing.reason().toStdString());
    cancel();
    if (store.store_verified(kCredentialName, value).is_err())
        return Result<void>::err(
            tr("Could not save and verify the Quant Data key in encrypted storage.").toStdString());
    return Result<void>::ok();
}

Result<void> QuantDataClient::remove_api_key() {
    cancel();
    auto& store = SecureStorage::instance();
    const auto existing = store.read(kCredentialName);
    if (existing.is_not_found())
        return Result<void>::ok();
    if (existing.failed())
        return Result<void>::err(existing.reason().toStdString());
    if (store.remove(kCredentialName).is_err())
        return Result<void>::err(tr("Could not remove the Quant Data key from encrypted storage.").toStdString());
    return Result<void>::ok();
}

void QuantDataClient::cancel() {
    auto* reply = active_.data();
    if (!reply)
        return;
    active_.clear();
    disconnect(reply, nullptr, this, nullptr);
    reply->abort();
    reply->deleteLater();
}

void QuantDataClient::fetch(const quantdata::FlowQuery& query, const QJsonArray& cursor) {
    cancel();
    const QString invalid = quantdata::validate_query(query);
    if (!invalid.isEmpty()) {
        emit request_failed(invalid);
        return;
    }
    post(quantdata::flow_endpoint(), quantdata::request_body(query, cursor),
         [this](const QJsonObject& page) { emit response_received(page); });
}

void QuantDataClient::fetch_analytics(quantdata::AnalyticsKind kind, const quantdata::AnalyticsQuery& query) {
    cancel();
    const QString invalid = quantdata::validate_analytics(kind, query);
    if (!invalid.isEmpty()) {
        emit request_failed(invalid);
        return;
    }
    post(quantdata::analytics_endpoint(kind), quantdata::analytics_request_body(kind, query),
         [this, kind, query](const QJsonObject& payload) {
             const auto page = quantdata::parse_analytics(kind, query, payload);
             if (!page.error.isEmpty())
                 emit request_failed(page.error);
             else
                 emit analytics_received(page);
         });
}

void QuantDataClient::post(const QUrl& endpoint, const QJsonObject& payload,
                           std::function<void(const QJsonObject&)> receive) {
    auto& store = SecureStorage::instance();
    const auto stored = store.read(kCredentialName);
    if (stored.failed()) {
        emit request_failed(stored.reason());
        return;
    }
    if (!stored.found() || !valid_key(stored.value)) {
        emit request_failed(tr("Save a valid Quant Data API key before requesting provider data."));
        return;
    }

    QNetworkRequest request(endpoint);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    request.setAttribute(QNetworkRequest::CacheSaveControlAttribute, false);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::AuthenticationReuseAttribute, QNetworkRequest::Manual);
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    request.setRawHeader("Accept", "application/json");
    request.setRawHeader("Authorization", "Bearer " + stored.value.toLatin1());
    request.setTransferTimeout(kRequestDeadlineMs);

    const auto generation = store.generation();
    const QByteArray body = QJsonDocument(payload).toJson(QJsonDocument::Compact);
    auto* reply = network_->post(request, body);
    active_ = reply;
    reply->setReadBufferSize(kResponseLimit + 1);
    connect(reply, &QNetworkReply::readyRead, this, [this, reply] {
        if (active_ == reply && reply->bytesAvailable() > kResponseLimit) {
            cancel();
            emit request_failed(tr("The Quant Data response exceeded the size limit."));
        }
    });
    QTimer::singleShot(kRequestDeadlineMs, this, [this, pending = QPointer<QNetworkReply>(reply)] {
        if (pending && active_ == pending) {
            cancel();
            emit request_failed(tr("The Quant Data request timed out."));
        }
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, generation, receive = std::move(receive)] {
        if (active_ != reply)
            return;
        active_.clear();
        reply->deleteLater();
        const QString error = response_error(reply);
        if (!error.isEmpty()) {
            emit request_failed(error);
            return;
        }
        // A different window may have removed or replaced the key during this fetch.
        auto& credentials = SecureStorage::instance();
        if (credentials.generation() != generation) {
            const auto current = credentials.read(kCredentialName);
            if (!current.found() ||
                reply->request().rawHeader("Authorization") != "Bearer " + current.value.toLatin1()) {
                emit request_failed(tr("The saved Quant Data key changed. Request the page again."));
                return;
            }
        }
        if (reply->bytesAvailable() > kResponseLimit) {
            emit request_failed(tr("The Quant Data response exceeded the size limit."));
            return;
        }
        const auto document = QJsonDocument::fromJson(reply->readAll());
        if (!document.isObject()) {
            emit request_failed(tr("Quant Data returned an invalid JSON response."));
            return;
        }
        receive(document.object());
    });
}

} // namespace fincept::services
