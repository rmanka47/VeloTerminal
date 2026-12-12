#include "services/quant_data/QuantDataClient.h"

#include "services/quant_data/QuantDataFlow.h"
#include "services/unusual_whales/UnusualWhalesAccountActions.h"
#include "services/unusual_whales/UnusualWhalesRequest.h"
#include "storage/secure/SecureStorage.h"

#include <QCryptographicHash>
#include <QJsonDocument>
#include <QMutex>
#include <QMutexLocker>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSet>
#include <QTimer>

#include <utility>

namespace fincept::services {
namespace {

constexpr qint64 kResponseLimit = 8 * 1024 * 1024;
constexpr int kRequestDeadlineMs = 30000;

QByteArray credential_stamp(const QString& token, quint64 generation) {
    // valid_token() excludes NUL, so the hash input unambiguously separates the token and generation.
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hash.addData(token.toLatin1());
    hash.addData(QByteArray(1, '\0'));
    hash.addData(QByteArray::number(generation));
    return hash.result();
}

// All native REST consumers of a provider token share its backoff. Store only
// a non-reversible fingerprint; expiry and account replacement are independent.
QMutex throttle_mutex;
QHash<QByteArray, QDateTime> retry_times;

QDateTime retry_after(const QNetworkReply* reply, QDateTime now) {
    const auto header = reply->rawHeader("Retry-After").trimmed();
    bool ok = false;
    const auto seconds = header.toLongLong(&ok);
    if (ok && seconds >= 0)
        return now.addSecs(qBound<qint64>(1, seconds, 86400 * 30LL));
    const auto date = QDateTime::fromString(QString::fromLatin1(header), Qt::RFC2822Date);
    return date > now ? date.toUTC() : now.addSecs(60);
}
QDateTime wait_until(const QByteArray& identity, QDateTime now) {
    QMutexLocker lock(&throttle_mutex);
    retry_times.removeIf([&](QHash<QByteArray, QDateTime>::iterator item) { return item.value() <= now; });
    return retry_times.value(identity);
}

QString changed_account() {
    return QuantDataClient::tr("The account credentials changed. Review the change again before submitting.");
}

QString response_error(const QNetworkReply* reply) {
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status == 401)
        return QuantDataClient::tr("Unusual Whales rejected the API key. Check the saved key.");
    if (status == 403)
        return QuantDataClient::tr("Unusual Whales denied access. Check your API plan and data entitlements.");
    if (status == 400 || status == 422)
        return QuantDataClient::tr("Unusual Whales could not fulfill this query. Check the session date and filters.");
    if (status == 429)
        return QuantDataClient::tr("The Unusual Whales rate limit was reached. Try again later.");
    if (status >= 300 && status < 400)
        return QuantDataClient::tr("Unusual Whales redirected the request. The redirect was blocked.");
    if (status >= 400)
        return QuantDataClient::tr("Unusual Whales returned HTTP %1.").arg(status);
    if (reply->error() == QNetworkReply::TimeoutError)
        return QuantDataClient::tr("The Unusual Whales request timed out.");
    if (reply->error() == QNetworkReply::SslHandshakeFailedError)
        return QuantDataClient::tr("The secure connection to Unusual Whales failed.");
    if (reply->error() != QNetworkReply::NoError || status < 200)
        return QuantDataClient::tr("Could not complete the connection to Unusual Whales.");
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
    const auto stored = SecureStorage::instance().read(credential_name());
    if (stored.failed())
        return Result<bool>::err(stored.reason().toStdString());
    return Result<bool>::ok(stored.found());
}

Result<void> QuantDataClient::save_api_key(const QString& key) {
    const QString value = key.trimmed();
    if (!unusualwhales::valid_token(value))
        return Result<void>::err(
            tr("Enter the Unusual Whales API key without a Bearer prefix, spaces, or line breaks.").toStdString());
    auto& store = SecureStorage::instance();
    const auto existing = store.read(credential_name());
    if (existing.failed())
        return Result<void>::err(existing.reason().toStdString());
    cancel();
    if (store.store_verified(credential_name(), value).is_err())
        return Result<void>::err(
            tr("Could not save and verify the Unusual Whales key in encrypted storage.").toStdString());
    return Result<void>::ok();
}

Result<void> QuantDataClient::remove_api_key() {
    cancel();
    auto& store = SecureStorage::instance();
    const auto existing = store.read(credential_name());
    if (existing.is_not_found())
        return Result<void>::ok();
    if (existing.failed())
        return Result<void>::err(existing.reason().toStdString());
    if (store.remove(credential_name()).is_err())
        return Result<void>::err(tr("Could not remove the Unusual Whales key from encrypted storage.").toStdString());
    return Result<void>::ok();
}

void QuantDataClient::cancel() {
    last_http_status_ = 0;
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
    const QUrl url = quantdata::flow_endpoint(query, cursor);
    if (!url.isValid()) {
        emit request_failed(tr("The alert page cursor is invalid for this session."));
        return;
    }
    send_json(url, [this, query, cursor](const QJsonObject& payload, qsizetype) {
        const auto page = quantdata::parse_page(payload, query, cursor);
        if (!page.error.isEmpty())
            emit request_failed(page.error);
        else
            emit response_received(page);
    });
}

struct QuantDataClient::AnalyticsBatch {
    quantdata::AnalyticsKind kind;
    quantdata::AnalyticsQuery query;
    int index = 0;
    qsizetype bytes = 0;
    QJsonArray rows;
    QSet<QByteArray> seen_pages;
};

void QuantDataClient::fetch_analytics(quantdata::AnalyticsKind kind, const quantdata::AnalyticsQuery& query) {
    cancel();
    const QString invalid = quantdata::validate_analytics(kind, query);
    if (!invalid.isEmpty()) {
        emit request_failed(invalid);
        return;
    }
    auto batch = std::make_shared<AnalyticsBatch>();
    batch->kind = kind;
    batch->query = query;
    fetch_analytics_page(batch);
}

void QuantDataClient::fetch_analytics_page(const std::shared_ptr<AnalyticsBatch>& batch) {
    const auto url = quantdata::analytics_endpoint(batch->kind, batch->query, batch->index);
    send_json(url, [this, batch](const QJsonObject& payload, qsizetype bytes) {
        QJsonObject complete = payload;
        if (batch->kind != quantdata::AnalyticsKind::Drift) {
            const auto data = payload.value("data");
            if (!data.isArray()) {
                emit request_failed(tr("Unusual Whales returned an invalid exposure page."));
                return;
            }
            const auto rows = data.toArray();
            batch->bytes += bytes;
            if (batch->bytes > 32 * 1024 * 1024 || batch->index >= 64) {
                emit request_failed(tr("The exposure snapshot exceeds the supported size. Try a specific expiration."));
                return;
            }
            if (!rows.isEmpty()) {
                const auto digest = QCryptographicHash::hash(QJsonDocument(rows).toJson(QJsonDocument::Compact),
                                                             QCryptographicHash::Sha256);
                if (batch->seen_pages.contains(digest)) {
                    emit request_failed(tr("Unusual Whales repeated an exposure page. Request the snapshot again."));
                    return;
                }
                batch->seen_pages.insert(digest);
                for (const auto& row : rows)
                    batch->rows.append(row);
            }
            // The all-strike endpoint documents an empty terminal page; the
            // expiry-strike endpoint documents a page shorter than its limit.
            if (!rows.isEmpty() &&
                (!batch->query.expiration.isValid() || rows.size() >= quantdata::analytics_page_size)) {
                ++batch->index;
                fetch_analytics_page(batch);
                return;
            }
            complete.insert("data", batch->rows);
        }
        const auto page = quantdata::parse_analytics(batch->kind, batch->query, complete);
        if (!page.error.isEmpty())
            emit request_failed(page.error);
        else
            emit analytics_received(page);
    });
}

void QuantDataClient::fetch_research(const QUrl& url) {
    cancel();
    send_json(
        url, [this](const QJsonObject& payload, qsizetype) { emit research_received(payload); }, ReplyShape::Research);
}

Result<QByteArray> QuantDataClient::account_credential_stamp() const {
    auto& store = SecureStorage::instance();
    const auto generation = store.generation();
    const auto stored = store.read(credential_name());
    if (!stored.found() || !unusualwhales::valid_token(stored.value))
        return Result<QByteArray>::err(
            tr("Save a valid Unusual Whales API key before reviewing an account change.").toStdString());
    if (store.generation() != generation)
        return Result<QByteArray>::err(changed_account().toStdString());
    return Result<QByteArray>::ok(credential_stamp(stored.value, generation));
}

void QuantDataClient::submit_account(const uwaccount::Request& request, const QByteArray& expected_stamp) {
    cancel();
    send_json(
        request.url(), [this](const QJsonObject& payload, qsizetype) { emit account_received(payload); },
        ReplyShape::Account, request.method(), request.body(), expected_stamp);
}

void QuantDataClient::send_json(const QUrl& endpoint, std::function<void(const QJsonObject&, qsizetype)> receive,
                                ReplyShape shape, const QByteArray& method, const QJsonObject& payload,
                                const QByteArray& expected_stamp) {
    last_http_status_ = 0;
    // Validate the exact HTTPS origin before accessing a stored token. The catalog
    // controls the operation; a redirect can never forward its Authorization header.
    const QString path = endpoint.path(QUrl::FullyDecoded);
    if (!endpoint.isValid() || endpoint.scheme() != QLatin1String("https") ||
        endpoint.host() != QLatin1String("api.unusualwhales.com") || endpoint.port(443) != 443 ||
        !endpoint.userInfo().isEmpty() || endpoint.hasFragment() || !path.startsWith(QLatin1String("/api/")) ||
        path.contains(QLatin1String("//")) || path.contains(QLatin1Char('\\')) ||
        path.split(QLatin1Char('/')).contains(QStringLiteral("..")) ||
        path.split(QLatin1Char('/')).contains(QStringLiteral("."))) {
        emit request_failed(tr("Invalid Unusual Whales API endpoint."));
        return;
    }
    auto& store = SecureStorage::instance();
    const auto generation = store.generation();
    const auto stored = store.read(credential_name());
    if (shape == ReplyShape::Account &&
        (!stored.found() || !unusualwhales::valid_token(stored.value) || generation != store.generation() ||
         expected_stamp.isEmpty() || credential_stamp(stored.value, generation) != expected_stamp)) {
        emit request_failed(changed_account());
        return;
    }
    if (stored.failed()) {
        emit request_failed(stored.reason());
        return;
    }
    if (!stored.found() || !unusualwhales::valid_token(stored.value)) {
        emit request_failed(tr("Save a valid Unusual Whales API key before requesting provider data."));
        return;
    }

    const auto identity = credential_stamp(stored.value, 0);
    if (const auto after = wait_until(identity, QDateTime::currentDateTimeUtc()); after.isValid()) {
        last_http_status_ = 429;
        emit request_failed(
            tr("Unusual Whales rate limit. Retry after %1 UTC.").arg(after.toUTC().toString(Qt::ISODate)));
        return;
    }
    auto request = unusualwhales::authenticated_request(endpoint, stored.value, "application/json", kRequestDeadlineMs);
    QNetworkReply* reply;
    if (shape == ReplyShape::Account) {
        // The immutable Request builder owns the endpoint/method/action allowlist.
        request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        const auto body = QJsonDocument(payload).toJson(QJsonDocument::Compact);
        if (method == "POST")
            reply = network_->post(request, body);
        else if (method == "PUT")
            reply = network_->put(request, body);
        else if (method == "DELETE")
            reply = payload.isEmpty() ? network_->deleteResource(request)
                                      : network_->sendCustomRequest(request, "DELETE", body);
        else {
            emit request_failed(tr("Unsupported Unusual Whales account action."));
            return;
        }
    } else {
        reply = network_->get(request);
    }
    active_ = reply;
    reply->setReadBufferSize(kResponseLimit + 1);
    connect(reply, &QNetworkReply::readyRead, this, [this, reply] {
        if (active_ == reply && reply->bytesAvailable() > kResponseLimit) {
            cancel();
            emit request_failed(tr("The Unusual Whales response exceeded the size limit."));
        }
    });
    QTimer::singleShot(kRequestDeadlineMs, this, [this, pending = QPointer<QNetworkReply>(reply)] {
        if (pending && active_ == pending) {
            cancel();
            emit request_failed(tr("The Unusual Whales request timed out."));
        }
    });
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, generation, shape, identity, receive = std::move(receive)] {
                if (active_ != reply)
                    return;
                active_.clear();
                reply->deleteLater();
                last_http_status_ = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                if (last_http_status_ == 429) {
                    const auto after = retry_after(reply, QDateTime::currentDateTimeUtc());
                    {
                        QMutexLocker lock(&throttle_mutex);
                        retry_times.insert(identity, qMax(after, retry_times.value(identity)));
                    }
                    emit request_failed(
                        tr("Unusual Whales rate limit. Retry after %1 UTC.").arg(after.toString(Qt::ISODate)));
                    return;
                }
                const QString error = response_error(reply);
                if (!error.isEmpty()) {
                    emit request_failed(error);
                    return;
                }
                // A different window may have removed or replaced the key during this fetch.
                auto& credentials = SecureStorage::instance();
                if (credentials.generation() != generation) {
                    const auto current = credentials.read(credential_name());
                    if (!current.found() ||
                        reply->request().rawHeader("Authorization") != "Bearer " + current.value.toLatin1()) {
                        emit request_failed(tr("The saved Unusual Whales key changed. Request the page again."));
                        return;
                    }
                }
                if (reply->bytesAvailable() > kResponseLimit) {
                    emit request_failed(tr("The Unusual Whales response exceeded the size limit."));
                    return;
                }
                const auto body = reply->readAll();
                if (shape == ReplyShape::Account && body.trimmed().isEmpty()) {
                    receive({}, 0);
                    return;
                }
                const auto document = QJsonDocument::fromJson(body);
                if (shape != ReplyShape::Object && document.isArray()) {
                    receive(QJsonObject{{QStringLiteral("data"), document.array()}}, body.size());
                    return;
                }
                if (!document.isObject()) {
                    emit request_failed(tr("Unusual Whales returned an invalid JSON response."));
                    return;
                }
                receive(document.object(), body.size());
            });
}

} // namespace fincept::services
