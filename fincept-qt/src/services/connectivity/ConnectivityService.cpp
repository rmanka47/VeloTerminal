#include "services/connectivity/ConnectivityService.h"

#include "core/config/AppConfig.h"
#include "core/logging/Logger.h"
#include "datahub/DataHub.h"
#include "datahub/TopicPolicy.h"
#include "network/http/HttpClient.h"
#include "services/connectivity/HealthProbe.h"

#include <QDateTime>
#include <QJsonObject>
#include <QUrl>

#include <algorithm>
#include <chrono>

namespace fincept::services {

namespace connectivity_service_detail {

constexpr const char* kConnectivityServiceTag = "ConnectivityService";
constexpr const char* kConnectivityHealthTopic = "system:health";
// GET /health runs a database round trip on the server. Every visible dashboard
// status bar probed every 30 s (120 an hour per terminal, idle or not); a latency
// lamp does not need that. A manual refresh observes the server's minimum interval.
constexpr int kMinIntervalMs = 20 * 1000;
constexpr int kConnectivityHealthyTtlMs = 2 * 60 * 1000;
// After a failed probe the reading ages out sooner, so a recovered backend is
// picked up within ~30 s — not every 15 s from every terminal while it is down.
constexpr int kConnectivityFailedTtlMs = 30 * 1000;

} // namespace connectivity_service_detail

namespace csd = connectivity_service_detail;

ConnectivityService& ConnectivityService::instance() {
    static ConnectivityService s;
    return s;
}

ConnectivityService::ConnectivityService(QObject* parent) : QObject(parent), probe_(new HealthProbe(this)) {
    connect(probe_, &HealthProbe::completed, this, &ConnectivityService::publish_reading);
}

QString ConnectivityService::health_topic() {
    return QString::fromLatin1(csd::kConnectivityHealthTopic);
}

void ConnectivityService::ensure_registered_with_hub() {
    if (hub_registered_)
        return;
    auto& hub = fincept::datahub::DataHub::instance();
    hub.register_producer(this);

    fincept::datahub::TopicPolicy policy;
    policy.ttl_ms = csd::kConnectivityHealthyTtlMs;
    policy.min_interval_ms = csd::kMinIntervalMs;
    // Slightly above the request's own timeout so the hub never declares the
    // probe stuck while the reply is still allowed to arrive.
    policy.refresh_timeout_ms = HealthProbe::timeout_ms + 5000;
    hub.set_policy(health_topic(), policy);

    hub_registered_ = true;
    LOG_DEBUG(csd::kConnectivityServiceTag, "Registered with DataHub (system:health)");
}

QStringList ConnectivityService::topic_patterns() const {
    return {health_topic()};
}

void ConnectivityService::refresh(const QStringList& topics) {
    if (!topics.contains(health_topic()))
        return;
    const QUrl base(AppConfig::instance().api_base_url());
    // A forced DataHub refresh can bypass its normal minimum interval. Do not
    // repoll a rate-limited server or renew the timestamp of the original sample.
    if (!next_probe_.hasExpired() && !last_reading_.isEmpty() &&
        last_reading_.value("endpoint").toString() == base.host()) {
        const auto remaining = std::max<qint64>(1, expires_.remainingTime());
        datahub::DataHub::instance().publish(health_topic(), last_reading_, std::chrono::milliseconds(remaining));
        return;
    }
    probe_->request(base);
}

void ConnectivityService::publish_reading(QJsonObject reading, const QByteArray& interval, const QByteArray& retry) {
    const bool ok = reading.value("ok").toBool();
    const auto endpoint = reading.value("endpoint").toString();
    const auto error = reading.value("error").toString();
    const int status = reading.value("http_status").toInt();
    auto server_min = HttpClient::poll_interval_ms(interval);
    if (!ok && !retry.isEmpty()) {
        const auto retry_date = QDateTime::fromString(QString::fromLatin1(retry), Qt::RFC2822Date);
        const auto delay = retry_date.isValid() ? QDateTime::currentDateTimeUtc().msecsTo(retry_date)
                                                : HttpClient::poll_interval_ms(retry);
        server_min = std::max(server_min, std::min(delay, HttpClient::kMaxPollIntervalMs));
    }
    const auto minimum = std::max<qint64>(csd::kMinIntervalMs, server_min);
    const auto ttl = std::max<qint64>(ok ? csd::kConnectivityHealthyTtlMs : csd::kConnectivityFailedTtlMs, minimum);
    next_probe_ = QDeadlineTimer(minimum, Qt::PreciseTimer);
    expires_ = QDeadlineTimer(ttl, Qt::PreciseTimer);
    reading["interval_ms"] = ttl;
    last_reading_ = reading;

    auto& logger = Logger::instance();
    const QString state_key = QStringLiteral("backend|") + endpoint;
    if (ok) {
        LogTransition was;
        if (logger.transition_possible(0) && logger.transition(csd::kConnectivityServiceTag, state_key, 0, &was))
            LOG_INFO(csd::kConnectivityServiceTag,
                     logf("Backend reachable again", {{"endpoint", endpoint},
                                                      {"outage_s", was.ms_in_previous / 1000},
                                                      {"failed_probes", was.observations_in_previous}}));
    } else if (logger.transition(csd::kConnectivityServiceTag, state_key, 1)) {
        LOG_WARN(csd::kConnectivityServiceTag,
                 logf("Backend unreachable", {{"endpoint", endpoint}, {"status", status}, {"error", error}}));
    } else {
        LOG_DEBUG(csd::kConnectivityServiceTag,
                  logf("Health probe failed", {{"endpoint", endpoint}, {"status", status}, {"error", error}}));
    }
    datahub::DataHub::instance().publish(health_topic(), reading, std::chrono::milliseconds(ttl));
}

} // namespace fincept::services
