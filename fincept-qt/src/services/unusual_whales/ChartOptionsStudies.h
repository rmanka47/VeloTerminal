#pragma once

#include <QDateTime>
#include <QJsonObject>
#include <QPointF>
#include <QString>
#include <QUrl>
#include <QVector>

namespace fincept::uwstudies {

struct Study {
    QString id;
    QString name;
    QString scope;
    QString unit;
    bool price_overlay = false;
};

struct Query {
    QString id;
    QString ticker;
    QDate session; // US/Eastern trading date
};

struct Series {
    QString name;
    QVector<QPointF> points; // UTC epoch milliseconds, then value in the study's units
};

struct Level {
    QString name;
    double price = 0;
};

struct Result {
    QVector<Series> series;
    QVector<Level> levels; // snapshot price levels, not historical time series
    QDateTime as_of;
    QString error;
};

const QVector<Study>& registry();
QString validate(const Query& query);
QUrl endpoint(const Query& query);
Result parse(const Query& query, const QJsonObject& payload);
Result sample(const Query& query);

} // namespace fincept::uwstudies
