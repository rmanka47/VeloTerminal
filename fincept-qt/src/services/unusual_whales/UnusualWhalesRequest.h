#pragma once

#include <QNetworkRequest>

namespace fincept::unusualwhales {
inline bool valid_token(const QString& value) {
    if (value.isEmpty() || value.size() > 4096)
        return false;
    for (const QChar c : value)
        if (c.unicode() < 0x21 || c.unicode() > 0x7e)
            return false;
    return true;
}

// Callers construct the URL from a fixed, validated Unusual Whales HTTPS origin.
inline QNetworkRequest authenticated_request(const QUrl& url, const QString& token, const QByteArray& accept,
                                             int timeout_ms) {
    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    request.setAttribute(QNetworkRequest::CacheSaveControlAttribute, false);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::AuthenticationReuseAttribute, QNetworkRequest::Manual);
    request.setRawHeader("Accept", accept);
    request.setRawHeader("Authorization", "Bearer " + token.toLatin1());
    request.setTransferTimeout(timeout_ms);
    return request;
}
} // namespace fincept::unusualwhales
