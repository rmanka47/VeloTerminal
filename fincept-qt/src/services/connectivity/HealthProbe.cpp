#include "services/connectivity/HealthProbe.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>

#include <algorithm>

namespace fincept::services {

namespace {
QString failure_reason(QNetworkReply::NetworkError error, int status, bool timeout) {
    if (timeout)
        return HealthProbe::tr("Timeout after %1 ms").arg(HealthProbe::timeout_ms);
    if (status >= 300)
        return QStringLiteral("HTTP %1").arg(status);
    switch (error) {
        case QNetworkReply::HostNotFoundError:
            return HealthProbe::tr("Host lookup failed");
        case QNetworkReply::SslHandshakeFailedError:
            return HealthProbe::tr("TLS handshake failed");
        case QNetworkReply::ConnectionRefusedError:
            return HealthProbe::tr("Connection refused");
        case QNetworkReply::RemoteHostClosedError:
            return HealthProbe::tr("Peer closed the connection");
        default:
            // Qt's errorString can contain the full URL. Keep paths and credentials out of telemetry.
            return HealthProbe::tr("Network error %1").arg(int(error));
    }
}
} // namespace

// This object and all replies are destroyed on the I/O thread. Only one
// request may be pending, so timing state belongs to that request alone.
struct HealthProbe::Transport final : QObject {
    QNetworkAccessManager* network = nullptr;
    qint64 sent = -1;
    qint64 headers = -1;
    int sends = 0;
    bool connecting = false;
    bool encrypted = false;
    bool expired = false;

    void get(HealthProbe* owner, const QUrl& url, QElapsedTimer started) {
        if (!network)
            network = new QNetworkAccessManager(this);
        sent = headers = -1;
        sends = 0;
        connecting = encrypted = expired = false;

        QNetworkRequest req(url);
        req.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
        req.setAttribute(QNetworkRequest::CacheSaveControlAttribute, false);
        req.setAttribute(QNetworkRequest::ConnectionCacheExpiryTimeoutSecondsAttribute, keep_connection_seconds);
        req.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
        req.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
        req.setAttribute(QNetworkRequest::AuthenticationReuseAttribute, QNetworkRequest::Manual);
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
        req.setMaximumRedirectsAllowed(2);
        req.setTransferTimeout(timeout_ms);
        auto* reply = network->get(req);
        connect(reply, &QNetworkReply::socketStartedConnecting, reply, [this] { connecting = true; });
        connect(reply, &QNetworkReply::encrypted, reply, [this] { encrypted = true; });
        connect(reply, &QNetworkReply::requestSent, reply, [this, started] {
            ++sends;
            sent = started.elapsed();
        });
        connect(reply, &QNetworkReply::metaDataChanged, reply, [this, started] {
            if (headers < 0)
                headers = started.elapsed();
        });
        // The transfer timeout alone is an inactivity timeout. A trickling
        // response must not leave the DataHub topic in flight indefinitely.
        const auto left = std::max<qint64>(0, timeout_ms - started.elapsed());
        QTimer::singleShot(int(left), Qt::PreciseTimer, reply, [this, reply] {
            if (!reply->isFinished()) {
                expired = true;
                reply->abort();
            }
        });
        connect(reply, &QNetworkReply::finished, reply, [this, reply, started, owner] {
            const auto elapsed = started.elapsed();
            const auto now = QDateTime::currentMSecsSinceEpoch();
            const auto code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const auto error = reply->error();
            const bool timeout = expired || error == QNetworkReply::TimeoutError || elapsed > timeout_ms;
            const bool ok = !timeout && error == QNetworkReply::NoError && code >= 200 && code < 300;
            QJsonObject reading{
                {"ok", ok},
                {"latency_ms", ok ? elapsed : -1},
                {"elapsed_ms", elapsed},
                {"http_status", code},
                {"error", ok ? QString{} : failure_reason(error, code, timeout)},
                {"checked_at_ms", now},
                {"endpoint", reply->url().host()},
                {"new_connection", connecting || encrypted},
                {"http2", reply->attribute(QNetworkRequest::Http2WasUsedAttribute).toBool()},
            };
            // Do not guess timing for a redirect, retry, or backend that
            // omitted a signal. The overall duration always includes them.
            if (sends == 1 && sent >= 0 && headers >= sent && elapsed >= headers) {
                reading["send_ms"] = sent;
                reading["wait_ms"] = headers - sent;
                reading["receive_ms"] = elapsed - headers;
            }
            const auto poll = reply->rawHeader("X-Poll-Interval");
            const auto retry = reply->rawHeader("Retry-After");
            reply->deleteLater();
            // A busy GUI can deliver a result much later. Report that cost
            // separately, without charging it to the remote service.
            QMetaObject::invokeMethod(
                owner,
                [owner, reading, started, elapsed, poll, retry]() mutable {
                    owner->pending_ = false;
                    if (!owner->stopped_) {
                        reading["handoff_ms"] = started.elapsed() - elapsed;
                        emit owner->completed(reading, poll, retry);
                    }
                },
                Qt::QueuedConnection);
        });
    }
};

HealthProbe::HealthProbe(QObject* parent) : QObject(parent) {
    if (auto* app = QCoreApplication::instance())
        connect(app, &QCoreApplication::aboutToQuit, this, &HealthProbe::stop);
}

HealthProbe::~HealthProbe() {
    stop();
}

void HealthProbe::stop() {
    if (stopped_)
        return;
    stopped_ = true;
    io_.quit();
    io_.wait();
}

void HealthProbe::request(const QUrl& base) {
    if (pending_ || stopped_)
        return;
    pending_ = true;
    QElapsedTimer started;
    started.start();
    if (!transport_) {
        io_.setObjectName(QStringLiteral("VeloApiHealth"));
        transport_ = new Transport;
        transport_->moveToThread(&io_);
        connect(&io_, &QThread::finished, transport_, &QObject::deleteLater);
        io_.start();
    }
    auto url = base.adjusted(QUrl::RemoveUserInfo | QUrl::RemoveQuery | QUrl::RemoveFragment);
    url.setPath(base.path() +
                (base.path().endsWith(QLatin1Char('/')) ? QStringLiteral("health") : QStringLiteral("/health")));
    QMetaObject::invokeMethod(
        transport_, [this, url, started] { transport_->get(this, url, started); }, Qt::QueuedConnection);
}

} // namespace fincept::services
