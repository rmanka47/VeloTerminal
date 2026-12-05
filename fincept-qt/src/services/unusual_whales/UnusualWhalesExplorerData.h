#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QMap>
#include <QStringList>
#include <QUrl>
#include <QVector>

namespace fincept::unusualwhales {

using Inputs = QMap<QString, QString>;

struct Dataset {
    QString title;
    QString group;
    QString path;
    QUrl documentation;
    QString access;
    QString file_type;
    bool personal = false;
    QVector<QJsonObject> parameters;
    QJsonObject fields;
    QJsonArray sample;
};

struct ResearchRequest {
    QUrl url;
    QString error;
};

const QVector<Dataset>& datasets();
ResearchRequest request_for(const Dataset& dataset, const Inputs& inputs);
QJsonArray result_rows(const QJsonObject& response);
QStringList result_columns(const QJsonArray& rows);
Inputs next_inputs(const Dataset& dataset, const Inputs& current, const QJsonObject& response);
QString recommended_value(const QJsonObject& parameter);
QJsonArray sample_rows(const Dataset& dataset);
QJsonArray field_rows(const Dataset& dataset);

} // namespace fincept::unusualwhales
