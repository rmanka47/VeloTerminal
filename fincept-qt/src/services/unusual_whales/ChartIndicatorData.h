#pragma once

#include <QDate>
#include <QJsonObject>
#include <QPointF>
#include <QStringList>
#include <QUrl>
#include <QVector>

namespace fincept::uwindicators {

// The provider's function name is the wire ID. Some functions have several outputs.
struct IndicatorSpec {
    QString function, label, unit;
    bool overlay = false;
    bool uses_period = false;
    bool uses_series = false;
};

struct Query {
    QString ticker, function, interval = QStringLiteral("daily");
    int period = 14;
    QString series = QStringLiteral("close"), month;
    QDate session;
};

struct Series {
    QString name;
    // x = epoch milliseconds, y = reported value. NaN y indicates an explicit gap.
    QVector<QPointF> points;
};

struct Result {
    QVector<Series> series;
    QString error;
};

const QVector<IndicatorSpec>& registry();
QStringList intervals();
bool is_intraday(const QString& interval);
QString validate(const Query& query);
QUrl endpoint(const Query& query);
Result parse(const Query& query, const QJsonObject& response);
Result sample(const Query& query);
QUrl price_endpoint(const Query& query);
Result parse_price(const Query& query, const QJsonObject& response);
Result sample_price(const Query& query);

} // namespace fincept::uwindicators
