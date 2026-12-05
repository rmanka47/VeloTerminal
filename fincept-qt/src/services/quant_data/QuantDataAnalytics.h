#pragma once

#include <QDateTime>
#include <QJsonObject>
#include <QMetaType>
#include <QString>
#include <QUrl>
#include <QVector>

#include <optional>

namespace fincept::quantdata {

enum class AnalyticsKind { Gamma, Drift, Nodes };
inline constexpr int analytics_page_size = 500;

/// A US options underlying, never a substituted futures contract.
struct AnalyticsQuery {
    QString ticker;
    QDate session_date; // US/Eastern trading date.
    QDate expiration;   // Invalid means all expirations. Net premium only supports all expirations.
};

struct StrikeExposure {
    double strike = 0;
    // Unusual Whales' signed call_gamma_oi + put_gamma_oi, USD per 1% underlying move.
    std::optional<double> gex;
};

struct DriftPoint {
    QDateTime time;             // One-minute tape_time, US/Eastern.
    double calls = 0, puts = 0; // Running call and put net premium, in USD.
    std::optional<double> spot; // The provider's optional close for this minute.
};

struct AnalyticsPage {
    QString ticker, source, error;
    QDate session_date, expiration;
    // Latest strike's GEX calculation price (an ATM estimate for indices), or the final minute close.
    std::optional<double> spot;
    // as_of is the latest strike calculation or minute start. Neither feed timestamps individual stock trades.
    QDateTime quote_time, as_of;
    QVector<StrikeExposure> strikes;
    QVector<DriftPoint> drift;
};

QString validate_analytics(AnalyticsKind kind, const AnalyticsQuery& query);
QUrl analytics_endpoint(AnalyticsKind kind, const AnalyticsQuery& query, int page = 0);
AnalyticsPage parse_analytics(AnalyticsKind kind, const AnalyticsQuery& query, const QJsonObject& payload);
AnalyticsPage sample_analytics(AnalyticsKind kind, const AnalyticsQuery& query);

} // namespace fincept::quantdata

Q_DECLARE_METATYPE(fincept::quantdata::AnalyticsPage)
