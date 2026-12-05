#include "services/quant_data/QuantDataAnalytics.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QMap>
#include <QRegularExpression>
#include <QSet>
#include <QTimeZone>

#include <cmath>
#include <utility>

namespace fincept::quantdata {
namespace {

const QTimeZone& eastern() {
    static const QTimeZone zone("America/New_York");
    return zone;
}

QString message(const char* text) {
    return QCoreApplication::translate("QuantDataAnalytics", text);
}

QString ticker_for(const AnalyticsQuery& query) {
    return query.ticker.trimmed().toUpper();
}

AnalyticsPage page_for(const AnalyticsQuery& query, const QString& source) {
    AnalyticsPage page;
    page.ticker = ticker_for(query);
    page.session_date = query.session_date;
    page.expiration = query.expiration;
    page.source = source;
    return page;
}

std::optional<double> number(const QJsonValue& value) {
    if (value.isDouble() && std::isfinite(value.toDouble()))
        return value.toDouble();
    return {};
}

std::optional<double> stock_price(const QJsonObject& object) {
    const auto value = number(object.value("stockPrice"));
    return value && *value > 0 ? value : std::nullopt;
}

QString parse_exposure(const QJsonObject& data, AnalyticsPage& page) {
    if (data.isEmpty())
        return {};
    if (!data.value(page.ticker).isObject())
        return message("Quant Data did not return exposure for the requested underlying.");
    const QJsonObject node = data.value(page.ticker).toObject();
    if (!node.value("exposureMap").isObject())
        return message("Quant Data did not return an exposure map for the requested underlying.");

    // Quant Data's Exposure By Strike API already scales its signed call and put legs.
    // Sum them once per numeric strike, across only the requested expirations.
    QMap<double, double> sums;
    const QJsonObject expiries = node.value("exposureMap").toObject();
    for (auto expiry = expiries.begin(); expiry != expiries.end(); ++expiry) {
        const QDate date = QDate::fromString(expiry.key(), Qt::ISODate);
        if (!date.isValid() || date.toString(Qt::ISODate) != expiry.key())
            return message("Quant Data returned an invalid expiration in the exposure map.");
        if (date < page.session_date || (page.expiration.isValid() && date != page.expiration))
            continue;
        if (!expiry.value().isObject())
            return message("Quant Data returned an invalid strike list.");
        const QJsonObject cells = expiry.value().toObject();
        QSet<double> seen;
        for (auto cell = cells.begin(); cell != cells.end(); ++cell) {
            bool ok = false;
            const double strike = cell.key().toDouble(&ok);
            if (!ok || !std::isfinite(strike) || strike <= 0 || seen.contains(strike) || !cell.value().isObject())
                return message("Quant Data returned an invalid or duplicated strike.");
            seen.insert(strike);
            const QJsonObject legs = cell.value().toObject();
            const auto call_value = legs.value("callExposure");
            const auto put_value = legs.value("putExposure");
            const auto call = number(call_value);
            const auto put = number(put_value);
            if ((!call && !call_value.isNull() && !call_value.isUndefined()) ||
                (!put && !put_value.isNull() && !put_value.isUndefined()))
                return message("Quant Data returned an invalid exposure value.");
            if (!call && !put)
                continue;
            const double total = sums.value(strike) + call.value_or(0) + put.value_or(0);
            if (!std::isfinite(total))
                return message("The aggregated exposure is outside the supported range.");
            sums.insert(strike, total);
        }
    }
    for (auto it = sums.begin(); it != sums.end(); ++it)
        page.strikes.append({it.key(), it.value()});
    if (!page.strikes.isEmpty())
        page.spot = stock_price(node);
    return {};
}

QString parse_drift(const QJsonObject& data, AnalyticsPage& page) {
    // The endpoint returns incremental net premium, already signed by Quant Data.
    // The original bucket set is sorted and accumulated afresh on every response.
    QMap<qint64, DriftPoint> buckets;
    for (auto item = data.begin(); item != data.end(); ++item) {
        bool ok = false;
        const qint64 ms = item.key().toLongLong(&ok);
        if (!ok || ms <= 0 || QString::number(ms) != item.key() || !item.value().isObject())
            return message("Quant Data returned an invalid drift bucket.");
        const QDateTime time = QDateTime::fromMSecsSinceEpoch(ms, eastern());
        if (!time.isValid() || time.date() != page.session_date)
            return message("Quant Data returned a drift bucket outside the requested trading date.");
        const QJsonObject values = item.value().toObject();
        const auto calls = number(values.value("netCallPremium"));
        const auto puts = number(values.value("netPutPremium"));
        if (!calls || !puts)
            return message("Quant Data did not supply both net premium values for a drift bucket.");
        buckets.insert(ms, {time, *calls, *puts, stock_price(values)});
    }
    double calls = 0, puts = 0;
    for (auto point : std::as_const(buckets)) {
        calls += point.calls;
        puts += point.puts;
        if (!std::isfinite(calls) || !std::isfinite(puts))
            return message("Cumulative net premium is outside the supported range.");
        point.calls = calls;
        point.puts = puts;
        page.drift.append(point);
    }
    if (!page.drift.isEmpty())
        page.spot = page.drift.last().spot;
    return {};
}

QJsonObject sample_exposure(const AnalyticsQuery& query, double scale, double spot) {
    const QDate friday = query.session_date.addDays(Qt::Friday - query.session_date.dayOfWeek());
    QJsonObject expiry_map;
    // Invented signed exposure in dollars per 1% move. The two expiries have distinct inventory.
    constexpr int calls[] = {8, 34, 51, 96, 65, 42, 110, 82, 41, 20, 8, 12, 6};
    constexpr int puts[] = {6, 18, 40, 55, 94, 122, 80, 47, 78, 18, 12, 5, 9};
    for (int week = 0; week < 2; ++week) {
        QJsonObject cells;
        for (int index = 0; index < 13; ++index) {
            const int offset = (index + week) % 13;
            const double unit = (week ? 41000.0 : 90000.0) * scale;
            cells.insert(QString::number((565 + index * 5) * scale),
                         QJsonObject{{"callExposure", calls[offset] * unit}, {"putExposure", -puts[offset] * unit}});
        }
        expiry_map.insert(friday.addDays(7 * week).toString(Qt::ISODate), cells);
    }
    return {{ticker_for(query), QJsonObject{{"exposureMap", expiry_map}, {"stockPrice", spot}}}};
}

QJsonObject sample_drift(const AnalyticsQuery& query, double scale, double spot) {
    const QDate friday = query.session_date.addDays(Qt::Friday - query.session_date.dayOfWeek());
    const QDate next = friday.addDays(7);
    if (query.expiration.isValid() && query.expiration != friday && query.expiration != next)
        return {};
    const double weight = query.expiration == friday ? 0.6 : query.expiration == next ? 0.4 : 1.0;
    const QDateTime open(query.session_date, QTime(9, 30), eastern());
    constexpr int call_dollars[] = {12000, 18000, -8000, 16000, -19000, 22000, 32000, -2000, -5000, -1000};
    constexpr int put_dollars[] = {8000, -13000, -5000, 18000, 15000, -26000, -11000, 5000, -9000, 1000};
    QJsonObject buckets;
    for (int i = 0; i < 60; ++i) {
        const int j = i % 10;
        const double move = i == 59 ? 0.0 : -0.025 * (59 - i) + 0.35 * std::sin(i * 0.38);
        const double price = std::round((spot + move * scale) * 100.0) / 100.0;
        buckets.insert(QString::number(open.addSecs(i * 300).toMSecsSinceEpoch()),
                       QJsonObject{{"netCallPremium", call_dollars[j] * weight * scale},
                                   {"netPutPremium", put_dollars[j] * weight * scale},
                                   {"stockPrice", price}});
    }
    return buckets;
}

} // namespace

QString validate_analytics(AnalyticsKind kind, const AnalyticsQuery& query) {
    if (kind != AnalyticsKind::Gamma && kind != AnalyticsKind::Drift && kind != AnalyticsKind::Nodes)
        return message("The requested Quant Data analysis is unavailable.");
    if (!query.session_date.isValid())
        return message("Choose a valid US trading date.");
    // Accept the provider's native underlying identifier only. Never translate a futures contract or exchange prefix.
    static const QRegularExpression ticker(QStringLiteral("^[A-Za-z][A-Za-z0-9.-]{0,31}$"));
    if (!ticker.match(query.ticker.trimmed()).hasMatch())
        return message("Enter one US options underlying, such as SPY or SPX.");
    if (query.expiration.isValid() && query.expiration < query.session_date)
        return message("Choose an option expiration on or after the session date.");
    return {};
}

QUrl analytics_endpoint(AnalyticsKind kind) {
    switch (kind) {
        case AnalyticsKind::Gamma:
        case AnalyticsKind::Nodes:
            return QUrl(QStringLiteral("https://api.quantdata.us/v1/options/tool/exposure-by-strike"));
        case AnalyticsKind::Drift:
            return QUrl(QStringLiteral("https://api.quantdata.us/v1/options/tool/net-drift"));
    }
    return {};
}

QJsonObject analytics_request_body(AnalyticsKind kind, const AnalyticsQuery& query) {
    QJsonObject filter{{"ticker", ticker_for(query)}};
    if (query.expiration.isValid())
        filter.insert("expirationDates", QJsonArray{query.expiration.toString(Qt::ISODate)});
    QJsonObject body{{"sessionDate", query.session_date.toString(Qt::ISODate)}, {"filter", filter}};
    if (kind == AnalyticsKind::Drift) {
        body.insert("aggregationPeriod", QStringLiteral("5m"));
    } else {
        body.insert("greekMode", QStringLiteral("GAMMA"));
        body.insert("representationMode", QStringLiteral("PER_ONE_PERCENT_MOVE"));
    }
    return body;
}

AnalyticsPage parse_analytics(AnalyticsKind kind, const AnalyticsQuery& query, const QJsonObject& payload) {
    const QString source = QStringLiteral("Quant Data");
    auto page = page_for(query, source);
    page.error = validate_analytics(kind, query);
    if (!page.error.isEmpty())
        return page;
    if (!payload.value("data").isObject()) {
        page.error = message("The Quant Data response is missing its analytics data.");
        return page;
    }
    const auto data = payload.value("data").toObject();
    const auto error = kind == AnalyticsKind::Drift ? parse_drift(data, page) : parse_exposure(data, page);
    if (!error.isEmpty()) {
        page = page_for(query, source);
        page.error = error;
    }
    return page;
}

AnalyticsPage sample_analytics(AnalyticsKind kind, const AnalyticsQuery& query) {
    const QString source = message("Simulated sample");
    auto page = page_for(query, source);
    page.error = validate_analytics(kind, query);
    if (!page.error.isEmpty() || query.session_date.dayOfWeek() > Qt::Friday)
        return page;
    if (page.ticker != QLatin1String("SPY") && page.ticker != QLatin1String("SPX"))
        return page;
    const double scale = page.ticker == QLatin1String("SPX") ? 10.0 : 1.0;
    const double spot = 597.25 * scale;
    const QJsonObject data =
        kind == AnalyticsKind::Drift ? sample_drift(query, scale, spot) : sample_exposure(query, scale, spot);
    page = parse_analytics(kind, query, {{"data", data}});
    page.source = source;
    if (!page.strikes.isEmpty() || !page.drift.isEmpty()) {
        page.as_of = QDateTime(query.session_date, QTime(14, 30), eastern());
        page.quote_time = page.as_of; // The deterministic fixture sets an explicit quote at this instant.
    }
    return page;
}

} // namespace fincept::quantdata
