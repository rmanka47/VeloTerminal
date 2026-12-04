#include "services/quant_data/QuantDataFlow.h"

#include <QCoreApplication>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QTimeZone>

#include <cmath>

namespace fincept::quantdata {
namespace {

const QTimeZone& eastern() {
    static const QTimeZone zone("America/New_York");
    return zone;
}

QString message(const char* text) {
    return QCoreApplication::translate("QuantDataFlow", text);
}

QDate end_of_week(QDate date) {
    return date.addDays(Qt::Sunday - date.dayOfWeek());
}

std::optional<double> number(const QJsonValue& value) {
    if (value.isDouble() && std::isfinite(value.toDouble()))
        return value.toDouble();
    return {};
}

std::optional<qint64> count(const QJsonValue& value) {
    const qint64 result = value.toInteger(-1);
    if (result >= 0)
        return result;
    return {};
}

FlowTrade parse_trade(const QJsonObject& item) {
    FlowTrade trade;
    trade.id = item.value("id").toString();
    trade.ticker = item.value("ticker").toString();
    trade.contract_type = item.value("contractType").toString();
    trade.side = item.value("tradeSideCode").toString();
    trade.consolidation = item.value("tradeConsolidationType").toString();
    trade.sentiment = item.value("sentimentType").toString();
    trade.expiration = QDate::fromString(item.value("expirationDate").toString(), Qt::ISODate);
    if (const auto time = count(item.value("tradeTime")))
        trade.trade_time = QDateTime::fromMSecsSinceEpoch(*time, eastern());
    trade.strike = number(item.value("strikePrice"));
    trade.premium = number(item.value("premium"));
    trade.option_price = number(item.value("optionPrice"));
    trade.stock_price = number(item.value("stockPrice"));
    trade.size = count(item.value("size"));
    trade.volume = count(item.value("volume"));
    trade.open_interest = count(item.value("openInterest"));
    if (const auto unusual = item.value("isUnusual"); unusual.isBool())
        trade.is_unusual = unusual.toBool();
    return trade;
}

// Invented examples only. Prices are per share, size is in standard 100-share contracts.
struct Example {
    const char* ticker;
    const char* type;
    const char* side;
    const char* grouping;
    const char* sentiment;
    double strike, underlying, price;
    int contracts, weeks_to_friday;
};

constexpr Example examples[] = {
    {"SPY", "CALL", "ASK", "SWEEP", "BULLISH", 600, 596.5, 2.50, 1200, 0},
    {"NVDA", "PUT", "BID", "BLOCK", "BULLISH", 145, 148.3, 3.10, 450, 1},
    {"AAPL", "CALL", "ABOVE_ASK", "SWEEP", "BULLISH", 245, 243.2, 2.00, 500, 0},
    {"TSLA", "PUT", "ASK", "SPLIT", "BEARISH", 310, 313.8, 4.40, 260, 0},
    {"QQQ", "PUT", "BELOW_BID", "BLOCK", "BULLISH", 515, 516.4, 6.20, 850, 2},
    {"MSFT", "CALL", "MID_MARKET", "BLOCK", "NEUTRAL", 440, 438.6, 4.80, 180, 1},
    {"AAPL", "PUT", "ASK", "SPLIT", "BEARISH", 240, 243.1, 1.30, 300, 0},
    {"SPY", "PUT", "BID", "SWEEP", "BULLISH", 590, 596.7, 5.15, 750, 2},
    {"AMZN", "CALL", "ASK", "BLOCK", "BULLISH", 220, 218.6, 2.25, 650, 0},
    {"TSLA", "CALL", "ABOVE_ASK", "SWEEP", "BULLISH", 320, 313.2, 5.00, 1000, 2},
    {"NVDA", "CALL", "ASK", "SPLIT", "BULLISH", 150, 148.1, 1.80, 525, 0},
    {"QQQ", "CALL", "BID", "BLOCK", "BEARISH", 520, 516.2, 2.80, 200, 0},
};

} // namespace

QUrl flow_endpoint() {
    return QUrl(QStringLiteral("https://api.quantdata.us/v1/options/tool/order-flow/consolidated"));
}

QDate today_eastern() {
    return QDateTime::currentDateTimeUtc().toTimeZone(eastern()).date();
}

QString validate_query(const FlowQuery& query) {
    if (!query.session_date.isValid())
        return message("Choose a valid session date.");
    if (!std::isfinite(query.min_premium) || query.min_premium < 0)
        return message("Minimum premium must be a nonnegative dollar amount.");
    static const QRegularExpression allowed(QStringLiteral("^[A-Za-z0-9.$^/:-]{0,32}$"));
    if (!allowed.match(query.ticker.trimmed()).hasMatch())
        return message("Enter one ticker or leave the ticker blank for all symbols.");
    return {};
}

QJsonObject request_body(const FlowQuery& query, const QJsonArray& cursor) {
    QJsonObject body{{"sessionDate", query.session_date.toString(Qt::ISODate)},
                     {"size", 50},
                     {"sort", QJsonObject{{"field", "tradeTime"}, {"direction", "DESCENDING"}}}};
    QJsonObject filter;
    const QString ticker = query.ticker.trimmed().toUpper();
    if (!ticker.isEmpty())
        filter.insert("ticker", ticker);
    if (query.min_premium > 0)
        filter.insert("premiumRange", QJsonObject{{"min", query.min_premium}});
    if (query.expiry_this_week && query.session_date.isValid()) {
        // Exact dates make both bounds inclusive, including same-day expirations.
        QJsonArray dates;
        for (int offset = 0; offset <= Qt::Sunday - query.session_date.dayOfWeek(); ++offset)
            dates.append(query.session_date.addDays(offset).toString(Qt::ISODate));
        filter.insert("expirationDates", dates);
    }
    if (!filter.isEmpty())
        body.insert("filter", filter);
    if (!cursor.isEmpty())
        body.insert("searchAfter", cursor);
    return body;
}

FlowPage parse_page(const QJsonObject& payload) {
    const auto data = payload.value("data");
    const auto cursor = payload.value("nextSearchAfter");
    if (!data.isArray())
        return {{}, {}, message("The options flow response is missing its trade list.")};
    if (!cursor.isUndefined() && !cursor.isNull() && !cursor.isArray())
        return {{}, {}, message("The options flow response contains an invalid page cursor.")};
    FlowPage page;
    page.next_cursor = cursor.toArray();
    const auto rows = data.toArray();
    page.trades.reserve(rows.size());
    for (const auto& row : rows) {
        if (!row.isObject())
            return {{}, {}, message("The options flow response contains an invalid trade.")};
        page.trades.append(parse_trade(row.toObject()));
    }
    return page;
}

FlowPage parse_page(const QByteArray& payload) {
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(payload, &error);
    if (error.error != QJsonParseError::NoError || !document.isObject())
        return {{}, {}, message("The options flow response is not a JSON object.")};
    return parse_page(document.object());
}

FlowPage sample_page(const FlowQuery& query, const QJsonArray& cursor) {
    if (auto error = validate_query(query); !error.isEmpty())
        return {{}, {}, error};
    if (query.session_date.dayOfWeek() > Qt::Friday)
        return {};

    const QString ticker = query.ticker.trimmed().toUpper();
    const QDate sunday = end_of_week(query.session_date);
    const QDate friday = sunday.addDays(-2);
    const QString prefix = QStringLiteral("sample-%1-").arg(query.session_date.toString(Qt::ISODate));
    constexpr int page_size = 8;
    FlowPage page;
    bool past_cursor = cursor.isEmpty();
    int index = 0;
    for (const auto& example : examples) {
        const int sequence = ++index;
        const auto id = prefix + QString::number(sequence);
        const auto expiry = friday.addDays(7 * example.weeks_to_friday);
        // Round to cents so a row exactly on a user-entered premium boundary matches.
        const double premium = std::round(example.price * 100) * example.contracts;
        if ((!ticker.isEmpty() && ticker != QLatin1String(example.ticker)) || premium < query.min_premium ||
            (query.expiry_this_week && expiry > sunday))
            continue;

        if (!past_cursor) {
            past_cursor = (cursor == QJsonArray{id});
            continue;
        }
        if (page.trades.size() == page_size) {
            page.next_cursor = QJsonArray{page.trades.last().id};
            break;
        }
        FlowTrade row;
        row.id = id;
        row.ticker = QString::fromLatin1(example.ticker);
        row.contract_type = QString::fromLatin1(example.type);
        row.side = QString::fromLatin1(example.side);
        row.consolidation = QString::fromLatin1(example.grouping);
        row.sentiment = QString::fromLatin1(example.sentiment);
        row.trade_time = QDateTime(query.session_date, QTime(15, 50).addSecs(-sequence * 863), eastern());
        row.expiration = expiry;
        row.strike = example.strike;
        row.option_price = example.price;
        row.stock_price = example.underlying;
        row.size = example.contracts;
        row.premium = premium;
        row.volume = example.contracts * 2 + sequence;
        row.open_interest = example.contracts * 5 + sequence * 11;
        row.is_unusual = example.contracts >= 600;
        page.trades.append(row);
    }
    if (!past_cursor)
        return {{}, {}, message("The sample cursor does not match the selected filters.")};
    return page;
}

} // namespace fincept::quantdata
