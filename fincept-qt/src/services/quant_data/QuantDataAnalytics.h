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

/// A single US options underlying. Futures/continuous contracts must not be mapped to an index or ETF by this API.
struct AnalyticsQuery {
    QString ticker;
    QDate session_date; // US/Eastern trading date
    QDate expiration;   // Invalid = aggregate all expirations.
};

struct StrikeExposure {
    double strike = 0;
    // Signed dealer dollar gamma per 1% underlying move. Quant Data already signs both legs.
    std::optional<double> gex;
};

struct DriftPoint {
    QDateTime time;             // Five-minute bucket start (US/Eastern).
    double calls = 0, puts = 0; // Cumulative signed net premium in USD, independently per leg.
    std::optional<double> spot; // Underlying price at this bucket's close, when supplied.
};

struct AnalyticsPage {
    QString ticker, source, error;
    QDate session_date, expiration;
    std::optional<double> spot;
    // A requested session and a bucket boundary are not exchange timestamps.
    // Invalid if the provider did not supply the corresponding exact time.
    QDateTime quote_time, as_of;
    QVector<StrikeExposure> strikes;
    QVector<DriftPoint> drift;
};

QString validate_analytics(AnalyticsKind kind, const AnalyticsQuery& query);
QUrl analytics_endpoint(AnalyticsKind kind);
QJsonObject analytics_request_body(AnalyticsKind kind, const AnalyticsQuery& query);
AnalyticsPage parse_analytics(AnalyticsKind kind, const AnalyticsQuery& query, const QJsonObject& payload);
AnalyticsPage sample_analytics(AnalyticsKind kind, const AnalyticsQuery& query);

} // namespace fincept::quantdata

Q_DECLARE_METATYPE(fincept::quantdata::AnalyticsPage)
