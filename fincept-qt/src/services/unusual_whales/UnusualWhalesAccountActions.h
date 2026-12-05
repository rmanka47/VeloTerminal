#pragma once

#include "core/result/Result.h"

#include <QJsonObject>
#include <QUrl>

namespace fincept::uwaccount {
enum class Action {
    CreateStocks,
    ReplaceStocks,
    DeleteStocks,
    AddTickers,
    RemoveTickers,
    CreateOptions,
    ReplaceOptions,
    DeleteOptions,
    Alert
};

class Request {
  public:
    const QUrl& url() const { return url_; }
    QByteArray method() const { return method_; }
    const QJsonObject& body() const { return body_; }

  private:
    friend Result<Request> prepare(Action action, const QString& id, const QJsonObject& body);
    Request(QUrl url, QByteArray method, QJsonObject body)
        : url_(std::move(url)), method_(std::move(method)), body_(std::move(body)) {}
    QUrl url_;
    QByteArray method_;
    QJsonObject body_;
};

/// Prepares a single documented account action. No network call, credentials or server state involved.
Result<Request> prepare(Action action, const QString& id, const QJsonObject& body);
bool is_stock(Action action);
bool needs_watchlist_id(Action action);
bool is_removal(Action action);
bool is_replacement(Action action);
bool names_watchlist(Action action);
QStringList colors();

} // namespace fincept::uwaccount
