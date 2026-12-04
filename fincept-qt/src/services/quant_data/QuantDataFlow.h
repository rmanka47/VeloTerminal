#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QUrl>
#include <QVector>

#include <optional>

namespace fincept::quantdata {

struct FlowQuery {
    QDate session_date;
    QString ticker;
    double min_premium = 0;
    bool expiry_this_week = false;
};

struct FlowTrade {
    QString id, ticker, contract_type, side, consolidation, sentiment;
    QDateTime trade_time; // Eastern time. Invalid when the source omits the timestamp.
    QDate expiration;
    std::optional<double> strike, premium, option_price, stock_price;
    std::optional<qint64> size, volume, open_interest;
    std::optional<bool> is_unusual;
};

struct FlowPage {
    QVector<FlowTrade> trades;
    QJsonArray next_cursor;
    QString error;
};

QUrl flow_endpoint();
QDate today_eastern();
QString validate_query(const FlowQuery& query);
QJsonObject request_body(const FlowQuery& query, const QJsonArray& cursor = {});
FlowPage parse_page(const QJsonObject& payload);
FlowPage parse_page(const QByteArray& payload);
FlowPage sample_page(const FlowQuery& query, const QJsonArray& cursor = {});

} // namespace fincept::quantdata
