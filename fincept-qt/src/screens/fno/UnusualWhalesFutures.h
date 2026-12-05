#pragma once

#include "core/result/Result.h"
#include "services/markets/MarketDataTypes.h"

#include <QDate>
#include <QJsonObject>
#include <QUrl>

namespace fincept::screens::fno::uwfutures {

struct Contract {
    QString symbol;
    QDate expiry;
};

QUrl contracts_url(const QString& product);
QUrl candles_url(const QString& product, const QString& symbol);
Result<QVector<Contract>> parse_contracts(const QJsonObject& reply, const QString& product, const QDate& active_on);
Result<QVector<services::HistoryPoint>> parse_candles(const QJsonObject& reply, const QDate& equity_session);

} // namespace fincept::screens::fno::uwfutures
