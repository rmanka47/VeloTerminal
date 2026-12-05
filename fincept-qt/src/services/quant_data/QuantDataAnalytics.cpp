#include "services/quant_data/QuantDataAnalytics.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QMap>
#include <QRegularExpression>
#include <QSet>
#include <QTimeZone>
#include <QUrlQuery>

#include <algorithm>
#include <cmath>
#include <utility>

namespace fincept::quantdata {
namespace {

const QTimeZone& eastern() {
    static const QTimeZone zone("America/New_York");
    return zone;
}

QString message(const char* text) {
    return QCoreApplication::translate("UnusualWhalesAnalytics", text);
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
    bool ok = value.isDouble();
    const double result = value.isString() ? value.toString().toDouble(&ok) : value.toDouble();
    if (ok && std::isfinite(result))
        return result;
    return {};
}

bool absent(const QJsonValue& value) {
    return value.isNull() || value.isUndefined();
}

QDateTime timestamp(const QJsonValue& value) {
    QString s = value.toString();
    // The documented examples use either ISO T or a space and an explicit UTC offset.
    static const QRegularExpression zone(QStringLiteral("(?:Z|[+-][0-9]{2}:[0-9]{2})$"));
    if (!zone.match(s).hasMatch())
        return {};
    if (s.size() > 10 && s[10] == QLatin1Char(' '))
        s[10] = QLatin1Char('T');
    return QDateTime::fromString(s, Qt::ISODateWithMs).toTimeZone(eastern());
}

bool matches(const QJsonObject& row, const QString& key, const QString& expected) {
    return !row.contains(key) || row.value(key).toString() == expected;
}

QString parse_exposure(const QJsonArray& data, AnalyticsPage& page) {
    QSet<double> seen;
    bool conflicting_price = false;
    for (const auto& value : data) {
        const QJsonObject row = value.toObject();
        if (!matches(row, QStringLiteral("ticker"), page.ticker) ||
            !matches(row, QStringLiteral("date"), page.session_date.toString(Qt::ISODate)) ||
            (page.expiration.isValid() &&
             !matches(row, QStringLiteral("expiry"), page.expiration.toString(Qt::ISODate))))
            return message("Unusual Whales returned gamma for a different ticker, session or expiration.");
        const auto strike = number(row.value("strike"));
        const auto call = number(row.value("call_gamma_oi"));
        const auto put = number(row.value("put_gamma_oi"));
        if (!strike || *strike <= 0 || seen.contains(*strike))
            return message("Unusual Whales returned a missing, invalid or duplicated gamma strike.");
        if (!call || !put || !std::isfinite(*call + *put))
            return message("Unusual Whales did not supply both valid open-interest gamma amounts for a strike.");
        seen.insert(*strike);
        // The documented OI formula adds the provider's signed legs. They are already in dollars per 1% move.
        page.strikes.append({*strike, *call + *put});

        const auto raw_time = row.value("time");
        const auto at = timestamp(raw_time);
        if (!absent(raw_time) && (!at.isValid() || at.date() != page.session_date))
            return message("A strike calculation time is invalid or outside the requested trading date.");
        const auto raw_price = row.value("price");
        const auto price = number(raw_price);
        if (!absent(raw_price) && (!price || *price <= 0))
            return message("Unusual Whales returned an invalid gamma reference price.");
        if (at.isValid() && (!page.as_of.isValid() || at > page.as_of)) {
            page.as_of = at;
            page.spot = price;
            conflicting_price = false;
        } else if (at.isValid() && at == page.as_of && price && !conflicting_price) {
            if (page.spot && *price != *page.spot) {
                page.spot.reset();
                conflicting_price = true;
            } else {
                page.spot = price;
            }
        }
    }
    std::sort(page.strikes.begin(), page.strikes.end(),
              [](const auto& a, const auto& b) { return a.strike < b.strike; });
    return {};
}

QString parse_premium(const QJsonArray& data, AnalyticsPage& page) {
    QMap<qint64, DriftPoint> minutes;
    for (const auto& value : data) {
        const auto row = value.toObject();
        const auto time = timestamp(row.value("tape_time"));
        if (!time.isValid() || time.date() != page.session_date || time.time().second() != 0 ||
            time.time().msec() != 0 || !matches(row, QStringLiteral("date"), page.session_date.toString(Qt::ISODate)) ||
            !matches(row, QStringLiteral("ticker"), page.ticker))
            return message("Unusual Whales returned an invalid minute or a different ticker or trading date.");
        const auto key = time.toMSecsSinceEpoch();
        if (minutes.contains(key))
            return message("Unusual Whales returned a duplicate net-premium minute.");
        const auto calls = number(row.value("net_call_premium"));
        const auto puts = number(row.value("net_put_premium"));
        if (!calls || !puts)
            return message("Unusual Whales did not supply both net premium amounts for a minute.");
        const auto raw_price = row.value("close");
        const auto close = number(raw_price);
        if (!absent(raw_price) && (!close || *close <= 0))
            return message("Unusual Whales returned an invalid minute closing price.");
        minutes.insert(key, {time, *calls, *puts, close});
    }
    double calls = 0, puts = 0;
    for (auto point : std::as_const(minutes)) {
        calls += point.calls;
        puts += point.puts;
        if (!std::isfinite(calls) || !std::isfinite(puts))
            return message("Cumulative net premium is outside the supported range.");
        point.calls = calls;
        point.puts = puts;
        page.drift.append(point);
    }
    if (!page.drift.isEmpty()) {
        page.spot = page.drift.last().spot;
        page.as_of = page.drift.last().time;
    }
    return {};
}

QJsonArray sample_exposure(const AnalyticsQuery& query, double scale, double spot) {
    const QDate friday = query.session_date.addDays(Qt::Friday - query.session_date.dayOfWeek());
    const QDate next = friday.addDays(7);
    if (query.expiration.isValid() && query.expiration != friday && query.expiration != next)
        return {};
    const auto at = QDateTime(query.session_date, QTime(14, 30), eastern()).toUTC().toString(Qt::ISODate);
    // Two fictional expirations with distinct inventory; the unfiltered endpoint sums each strike across both.
    constexpr int calls[] = {8, 34, 51, 96, 65, 42, 110, 82, 41, 20, 8, 12, 6};
    constexpr int puts[] = {6, 18, 40, 55, 94, 122, 80, 47, 78, 18, 12, 5, 9};
    QJsonArray rows;
    for (int i = 0; i < 13; ++i) {
        const auto first = query.expiration == next ? 0. : 90000. * scale;
        const auto second = query.expiration == friday ? 0. : 41000. * scale;
        const auto j = (i + 1) % 13;
        QJsonObject row{{"strike", (565 + 5 * i) * scale},
                        {"call_gamma_oi", calls[i] * first + calls[j] * second},
                        {"put_gamma_oi", -puts[i] * first - puts[j] * second},
                        {"price", spot},
                        {"time", at}};
        if (query.expiration.isValid())
            row.insert("expiry", query.expiration.toString(Qt::ISODate));
        rows.append(row);
    }
    return rows;
}

QJsonArray sample_premium(const AnalyticsQuery& query, double scale, double spot) {
    const QDateTime open(query.session_date, QTime(9, 30), eastern());
    constexpr int calls[] = {12000, 18000, -8000, 16000, -19000, 22000, 32000, -2000, -5000, -1000};
    constexpr int puts[] = {8000, -13000, -5000, 18000, 15000, -26000, -11000, 5000, -9000, 1000};
    QJsonArray rows;
    for (int i = 0; i < 60; ++i) {
        const int j = i % 10;
        const double move = i == 59 ? 0. : -0.025 * (59 - i) + 0.35 * std::sin(i * 0.38);
        rows.append(QJsonObject{{"tape_time", open.addSecs(i * 60).toUTC().toString(Qt::ISODate)},
                                {"net_call_premium", calls[j] * scale},
                                {"net_put_premium", puts[j] * scale},
                                {"close", std::round((spot + move * scale) * 100) / 100}});
    }
    return rows;
}
} // namespace

QString validate_analytics(AnalyticsKind kind, const AnalyticsQuery& query) {
    if (kind != AnalyticsKind::Gamma && kind != AnalyticsKind::Drift && kind != AnalyticsKind::Nodes)
        return message("The requested Unusual Whales analysis is unavailable.");
    if (!query.session_date.isValid())
        return message("Choose a valid US trading date.");
    static const QRegularExpression ticker(QStringLiteral("^[A-Za-z][A-Za-z0-9.-]{0,31}$"));
    if (!ticker.match(query.ticker.trimmed()).hasMatch())
        return message("Enter one US options underlying, such as SPY, SPX, QQQ or NDX.");
    if (kind == AnalyticsKind::Drift && query.expiration.isValid())
        return message("Unusual Whales net premium covers all expirations. Clear the expiration filter.");
    // For GEX the API resolves weekly option roots to the combined index book.
    static const QSet<QString> weekly_roots{QStringLiteral("SPXW"), QStringLiteral("NDXP"), QStringLiteral("RUTW"),
                                            QStringLiteral("VIXW")};
    if (kind != AnalyticsKind::Drift && weekly_roots.contains(ticker_for(query)))
        return message("Use the index ticker (SPX, NDX, RUT or VIX) for gamma. Unusual Whales combines weekly and "
                       "standard roots.");
    if (kind == AnalyticsKind::Nodes && !query.expiration.isValid())
        return message("Choose the exact expiration for this option chain.");
    if (query.expiration.isValid() && query.session_date < QDate(2025, 1, 16))
        return message("Unusual Whales expiry-specific spot gamma history starts on January 16, 2025.");
    if (query.expiration.isValid() && query.expiration < query.session_date)
        return message("Choose an option expiration on or after the session date.");
    return {};
}

QUrl analytics_endpoint(AnalyticsKind kind, const AnalyticsQuery& query, int page) {
    if (!validate_analytics(kind, query).isEmpty() || page < 0 || (kind == AnalyticsKind::Drift && page != 0))
        return {};
    QString path;
    QUrlQuery params;
    params.addQueryItem(QStringLiteral("date"), query.session_date.toString(Qt::ISODate));
    if (kind == AnalyticsKind::Drift) {
        path = QStringLiteral("net-prem-ticks");
    } else {
        path = query.expiration.isValid() ? QStringLiteral("spot-exposures/expiry-strike")
                                          : QStringLiteral("spot-exposures/strike");
        if (query.expiration.isValid())
            params.addQueryItem(QStringLiteral("expirations[]"), query.expiration.toString(Qt::ISODate));
        params.addQueryItem(QStringLiteral("limit"), QString::number(analytics_page_size));
        params.addQueryItem(QStringLiteral("page"), QString::number(page));
    }
    QUrl url(QStringLiteral("https://api.unusualwhales.com/api/stock/%1/%2").arg(ticker_for(query), path));
    url.setQuery(params);
    return url;
}

AnalyticsPage parse_analytics(AnalyticsKind kind, const AnalyticsQuery& query, const QJsonObject& payload) {
    const QString source = QStringLiteral("Unusual Whales");
    auto page = page_for(query, source);
    page.error = validate_analytics(kind, query);
    if (!page.error.isEmpty())
        return page;
    if (!payload.value("data").isArray()) {
        page.error = message("The Unusual Whales response is missing its analytics rows.");
        return page;
    }
    const auto data = payload.value("data").toArray();
    const auto error = kind == AnalyticsKind::Drift ? parse_premium(data, page) : parse_exposure(data, page);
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
    static const QMap<QString, double> scales{{QStringLiteral("SPY"), 1.},
                                              {QStringLiteral("SPX"), 10.},
                                              {QStringLiteral("QQQ"), .8},
                                              {QStringLiteral("NDX"), 40.}};
    if (!scales.contains(page.ticker))
        return page;
    const double scale = scales.value(page.ticker);
    const double spot = std::round(597.25 * scale * 100) / 100;
    const auto data =
        kind == AnalyticsKind::Drift ? sample_premium(query, scale, spot) : sample_exposure(query, scale, spot);
    page = parse_analytics(kind, query, {{"data", data}});
    page.source = source;
    return page;
}

} // namespace fincept::quantdata
