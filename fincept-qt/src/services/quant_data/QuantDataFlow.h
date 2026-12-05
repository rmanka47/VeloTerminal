#pragma once

#include <QDateTime>
#include <QJsonArray>
#include <QJsonObject>
#include <QMetaType>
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
    bool sweep_only = false;
};

/// One Unusual Whales rule-triggered alert may contain multiple option transactions.
struct FlowTrade {
    QString id, dedupe_key, ticker, contract_type, alert_rule;
    QDateTime trade_time; // Creation of the alert, in Eastern time.
    QDate expiration;
    std::optional<double> strike, premium, option_price, stock_price, ask_premium, bid_premium;
    std::optional<qint64> size, volume, open_interest, trade_count;
    std::optional<bool> has_sweep, has_floor, has_multileg, all_opening;
};

struct FlowPage {
    QVector<FlowTrade> trades;
    QJsonArray next_cursor;
    QString error;
    QString paging_note;
};

QDate today_eastern();
QString validate_query(const FlowQuery& query);
QUrl flow_endpoint(const FlowQuery& query, const QJsonArray& cursor = {});
FlowPage parse_page(const QJsonObject& payload, const FlowQuery& query, const QJsonArray& cursor = {});
FlowPage sample_page(const FlowQuery& query, const QJsonArray& cursor = {});

} // namespace fincept::quantdata

Q_DECLARE_METATYPE(fincept::quantdata::FlowPage)
