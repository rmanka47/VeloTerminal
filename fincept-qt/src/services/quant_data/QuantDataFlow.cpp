#include "services/quant_data/QuantDataFlow.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QTimeZone>
#include <QUrlQuery>

#include <cmath>
#include <limits>
#include <utility>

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
    bool ok = value.isDouble();
    const double result = value.isString() ? value.toString().toDouble(&ok) : value.toDouble();
    return ok && std::isfinite(result) && result >= 0 ? std::optional(result) : std::nullopt;
}

std::optional<qint64> count(const QJsonValue& value) {
    bool ok = false;
    const auto n = value.isString() ? value.toString().toLongLong(&ok) : value.toInteger(-1);
    if (n >= 0 && (!value.isString() || ok))
        return n;
    return {};
}

std::optional<bool> flag(const QJsonValue& value) {
    return value.isBool() ? std::optional(value.toBool()) : std::nullopt;
}

constexpr int first_limit = 50, continuation_limit = 500;

// The provider's RFC 3339 timestamps carry microseconds. QDateTime alone would
// truncate the cursor and skip alerts that share its millisecond.
std::optional<qint64> timestamp_us(const QString& value) {
    static const QRegularExpression pattern(QStringLiteral(
        R"(^([0-9]{4}-[0-9]{2}-[0-9]{2}[T ][0-9]{2}:[0-9]{2}:[0-9]{2})(?:\.([0-9]{1,6}))?(Z|[+-][0-9]{2}:[0-9]{2})$)"));
    const auto match = pattern.match(value);
    if (!match.hasMatch())
        return {};
    auto local = match.captured(1);
    local[10] = QLatin1Char('T');
    const auto t = QDateTime::fromString(local + match.captured(3), Qt::ISODate);
    if (!t.isValid() || t.toSecsSinceEpoch() < 0)
        return {};
    return t.toSecsSinceEpoch() * 1000000 + match.captured(2).leftJustified(6, QLatin1Char('0')).toInt();
}

QString rfc3339(qint64 us) {
    return QDateTime::fromSecsSinceEpoch(us / 1000000, QTimeZone::UTC)
               .toString(QStringLiteral("yyyy-MM-dd'T'HH:mm:ss")) +
           QStringLiteral(".%1Z").arg(us % 1000000, 6, 10, QLatin1Char('0'));
}

FlowTrade parse_trade(const QJsonObject& item, qint64 us) {
    FlowTrade trade;
    trade.id = item.value("id").toString();
    // id is absent in some documented responses. Keep the local fingerprint
    // separate so a UI never presents it as a vendor alert ID.
    trade.dedupe_key =
        trade.id.isEmpty()
            ? QString::fromLatin1(QCryptographicHash::hash(QJsonDocument(item).toJson(QJsonDocument::Compact),
                                                           QCryptographicHash::Sha256)
                                      .toHex())
            : trade.id;
    trade.ticker = item.value("ticker").toString().trimmed().toUpper();
    trade.contract_type = item.value("type").toString().toUpper();
    trade.alert_rule = item.value("alert_rule").toString();
    trade.expiration = QDate::fromString(item.value("expiry").toString(), Qt::ISODate);
    trade.trade_time = QDateTime::fromMSecsSinceEpoch(us / 1000, eastern());
    trade.strike = number(item.value("strike"));
    trade.premium = number(item.value("total_premium"));
    trade.option_price = number(item.value("price"));
    trade.stock_price = number(item.value("underlying_price"));
    trade.size = count(item.value("total_size"));
    trade.volume = count(item.value("volume"));
    trade.open_interest = count(item.value("open_interest"));
    trade.ask_premium = number(item.value("total_ask_side_prem"));
    trade.bid_premium = number(item.value("total_bid_side_prem"));
    trade.trade_count = count(item.value("trade_count"));
    trade.has_sweep = flag(item.value("has_sweep"));
    trade.has_floor = flag(item.value("has_floor"));
    trade.has_multileg = flag(item.value("has_multileg"));
    trade.all_opening = flag(item.value("all_opening_trades"));
    return trade;
}

// Invented alerts, including their rule, component trade count and premium split.
enum ExampleFlag { Sweep = 1, Floor = 2, Multileg = 4, Opening = 8 };
struct Example {
    const char* ticker;
    const char* type;
    const char* rule;
    int prints;
    double ask_fraction, strike, underlying, price;
    int contracts, weeks_to_friday, flags;
};
constexpr Example examples[] = {
    {"SPY", "CALL", "RepeatedHits", 8, .85, 600, 596.5, 2.50, 1200, 0, Sweep | Opening},
    {"NVDA", "PUT", "RepeatedHitsDescendingFill", 4, .13, 145, 148.3, 3.10, 450, 1, Floor},
    {"AAPL", "CALL", "RepeatedHitsAscendingFill", 6, .94, 245, 243.2, 2.00, 500, 0, Sweep},
    {"TSLA", "PUT", "RepeatedHits", 3, .87, 310, 313.8, 4.40, 260, 0, Multileg},
    {"QQQ", "PUT", "RepeatedHits", 5, .15, 515, 516.4, 6.20, 850, 2, Floor | Multileg},
    {"MSFT", "CALL", "RepeatedHits", 7, .24, 440, 438.6, 4.80, 180, 1, 0},
    {"AAPL", "PUT", "RepeatedHitsAscendingFill", 4, .90, 240, 243.1, 1.30, 300, 0, Opening},
    {"SPY", "PUT", "RepeatedHitsDescendingFill", 5, .21, 590, 596.7, 5.15, 750, 2, Sweep | Multileg},
    {"AMZN", "CALL", "RepeatedHits", 6, .78, 220, 218.6, 2.25, 650, 0, Floor},
    {"TSLA", "CALL", "RepeatedHitsAscendingFill", 9, .96, 320, 313.2, 5.00, 1000, 2, Sweep},
    {"NVDA", "CALL", "RepeatedHits", 8, .72, 150, 148.1, 1.80, 525, 0, Opening},
    {"QQQ", "CALL", "RepeatedHitsDescendingFill", 3, .14, 520, 516.2, 2.80, 200, 0, 0},
};

} // namespace

QDate today_eastern() {
    return QDateTime::currentDateTimeUtc().toTimeZone(eastern()).date();
}

QString validate_query(const FlowQuery& query) {
    if (!query.session_date.isValid())
        return message("Choose a valid session date.");
    if (!std::isfinite(query.min_premium) || query.min_premium < 0)
        return message("Minimum premium must be a nonnegative dollar amount.");
    static const QRegularExpression allowed(QStringLiteral("^[A-Za-z][A-Za-z0-9.-]{0,31}$"));
    if (!query.ticker.trimmed().isEmpty() && !allowed.match(query.ticker.trimmed()).hasMatch())
        return message("Enter one US options ticker or leave it blank for all symbols.");
    return {};
}

QUrl flow_endpoint(const FlowQuery& query, const QJsonArray& cursor) {
    if (!validate_query(query).isEmpty())
        return {};
    const qint64 start = query.session_date.startOfDay(eastern()).toSecsSinceEpoch() * 1000000;
    qint64 end = query.session_date.addDays(1).startOfDay(eastern()).toSecsSinceEpoch() * 1000000;
    if (!cursor.isEmpty()) {
        bool valid = false;
        const qint64 last = cursor.first().toString().toLongLong(&valid);
        if (cursor.size() != 1 || !valid || last < start || last >= end)
            return {};
        end = last + 1; // Re-read the boundary group, even when older_than is exclusive.
    }
    QUrl url(QStringLiteral("https://api.unusualwhales.com/api/option-trades/flow-alerts"));
    QUrlQuery params;
    params.addQueryItem("newer_than", rfc3339(start - 1));
    params.addQueryItem("older_than", rfc3339(end));
    params.addQueryItem("limit", QString::number(cursor.isEmpty() ? first_limit : continuation_limit));
    if (!query.ticker.trimmed().isEmpty())
        params.addQueryItem("ticker_symbol", query.ticker.trimmed().toUpper());
    if (query.min_premium > 0)
        params.addQueryItem("min_premium", QString::number(std::floor(query.min_premium), 'f', 0));
    if (query.sweep_only)
        params.addQueryItem("is_sweep", "true");
    if (query.expiry_this_week) {
        params.addQueryItem("min_dte", "0");
        params.addQueryItem("max_dte", QString::number(Qt::Sunday - query.session_date.dayOfWeek()));
    }
    url.setQuery(params);
    return url;
}

FlowPage parse_page(const QJsonObject& payload, const FlowQuery& query, const QJsonArray& cursor) {
    if (!payload.value("data").isArray())
        return {{}, {}, message("The Unusual Whales response is missing its alert list."), {}};
    const auto rows = payload.value("data").toArray();
    FlowPage page;
    qint64 oldest = std::numeric_limits<qint64>::max();
    const QString ticker = query.ticker.trimmed().toUpper();
    const auto upper = query.session_date.addDays(1).startOfDay(eastern()).toMSecsSinceEpoch() * 1000;
    const auto lower = query.session_date.startOfDay(eastern()).toMSecsSinceEpoch() * 1000;
    for (const auto& row : rows) {
        const auto item = row.toObject();
        const auto stamp = timestamp_us(item.value("created_at").toString());
        if (!stamp || item.value("ticker").toString().trimmed().isEmpty())
            return {{}, {}, message("An Unusual Whales alert is missing its ticker or timestamp."), {}};
        oldest = std::min(oldest, *stamp);
        if (*stamp < lower || *stamp >= upper)
            continue;
        auto trade = parse_trade(item, *stamp);
        if ((query.sweep_only && trade.has_sweep != true) || (!ticker.isEmpty() && trade.ticker != ticker) ||
            (query.min_premium > 0 && (!trade.premium || *trade.premium < query.min_premium)) ||
            (query.expiry_this_week && (!trade.expiration.isValid() || trade.expiration < query.session_date ||
                                        trade.expiration > end_of_week(query.session_date))))
            continue;
        page.trades.append(std::move(trade));
    }
    if (rows.size() >= (cursor.isEmpty() ? first_limit : continuation_limit) && oldest >= lower && oldest < upper) {
        if (!cursor.isEmpty() && oldest >= cursor.first().toString().toLongLong())
            page.paging_note =
                message("Time-based paging reached its limit at this timestamp; there may be more alerts.");
        else
            page.next_cursor = QJsonArray{QString::number(oldest)};
    }
    return page;
}

FlowPage sample_page(const FlowQuery& query, const QJsonArray& cursor) {
    if (auto error = validate_query(query); !error.isEmpty())
        return {{}, {}, error, {}};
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
        if (query.sweep_only && !(example.flags & Sweep))
            continue;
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
        row.dedupe_key = id;
        row.alert_rule = QString::fromLatin1(example.rule);
        row.trade_time = QDateTime(query.session_date, QTime(15, 50).addSecs(-sequence * 863), eastern());
        row.expiration = expiry;
        row.strike = example.strike;
        row.option_price = example.price;
        row.stock_price = example.underlying;
        row.size = example.contracts;
        row.premium = premium;
        row.volume = example.contracts * 2 + sequence;
        row.open_interest = example.contracts * 5 + sequence * 11;
        row.trade_count = example.prints;
        row.has_sweep = (example.flags & Sweep) != 0;
        row.has_floor = (example.flags & Floor) != 0;
        row.has_multileg = (example.flags & Multileg) != 0;
        row.all_opening = (example.flags & Opening) != 0;
        row.ask_premium = std::round(premium * example.ask_fraction * 100) / 100;
        row.bid_premium = std::round((premium - *row.ask_premium) * 0.8 * 100) / 100;
        page.trades.append(row);
    }
    if (!past_cursor)
        return {{}, {}, message("The sample cursor does not match the selected filters."), {}};
    return page;
}

} // namespace fincept::quantdata
