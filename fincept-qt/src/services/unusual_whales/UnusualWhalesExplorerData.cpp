#include "services/unusual_whales/UnusualWhalesExplorerData.h"

#include <QDate>
#include <QFile>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <cmath>
#include <limits>

namespace fincept::unusualwhales {
namespace {

QString text(const QJsonValue& value) {
    return value.toVariant().toString();
}

constexpr int max_default_rows = 250;

QVector<Dataset> read_catalog() {
    QFile file(QStringLiteral(":/unusual_whales/catalog.json"));
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const QJsonObject catalog = QJsonDocument::fromJson(file.readAll()).object();
    QFile sample_file(QStringLiteral(":/unusual_whales/samples.json"));
    const auto samples =
        sample_file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(sample_file.readAll()).object() : QJsonObject{};
    const auto registry = catalog.value("parameters").toArray();
    QVector<Dataset> result;
    for (const auto& entry : catalog.value("datasets").toArray()) {
        const auto item = entry.toObject();
        Dataset d;
        d.title = item.value("title").toString();
        d.group = item.value("group").toString();
        d.path = item.value("path").toString();
        d.access = item.value("access").toString();
        d.file_type = item.value("file").toString();
        d.fields = item.value("fields").toObject();
        d.sample = samples.value(d.path).toArray();
        d.personal = item.value("private").toBool();
        d.documentation =
            QUrl(QStringLiteral("https://api.unusualwhales.com/docs/operations/") + item.value("doc").toString());
        for (const auto& ix : item.value("parameters").toArray())
            d.parameters.append(registry.at(ix.toInt()).toObject());
        result.append(std::move(d));
    }
    return result;
}

QString validate(const QString& value, const QString& type, const QJsonObject& parameter) {
    static const QRegularExpression control(QStringLiteral("[\\x00-\\x1F\\x7F]"));
    if (control.match(value).hasMatch() || value.size() > 2048)
        return QStringLiteral("Use a value of up to 2,048 characters without control characters.");
    if (parameter.value("path").toBool() && (value == QLatin1String(".") || value == QLatin1String("..") ||
                                             value.contains('/') || value.contains('\\') || value.contains('%')))
        return QStringLiteral("Enter one path value, without a slash or encoded characters.");
    const auto choices = parameter.value("choices").toArray();
    if (!choices.isEmpty() &&
        std::none_of(choices.begin(), choices.end(), [&](const auto& entry) { return text(entry) == value; }))
        return QStringLiteral("Choose a documented value.");
    if (type == QLatin1String("boolean") && value != QLatin1String("true") && value != QLatin1String("false"))
        return QStringLiteral("Enter true or false.");
    if (type == QLatin1String("date") && QDate::fromString(value, Qt::ISODate).toString(Qt::ISODate) != value)
        return QStringLiteral("Use a valid date in YYYY-MM-DD format.");
    if (type == QLatin1String("integer") || type == QLatin1String("number")) {
        bool valid;
        const double number =
            type == QLatin1String("integer") ? static_cast<double>(value.toLongLong(&valid)) : value.toDouble(&valid);
        if (!valid || !std::isfinite(number))
            return type == QLatin1String("integer") ? QStringLiteral("Enter a whole number.")
                                                    : QStringLiteral("Enter a finite number.");
        if (parameter.contains("min") && number < parameter.value("min").toDouble())
            return QStringLiteral("Minimum is %1.").arg(text(parameter.value("min")));
        if (parameter.contains("max") && number > parameter.value("max").toDouble())
            return QStringLiteral("Maximum is %1.").arg(text(parameter.value("max")));
    }
    return {};
}

QStringList names(const Dataset& dataset) {
    QStringList result;
    for (const auto& p : dataset.parameters)
        result.append(p.value("name").toString());
    return result;
}

} // namespace

const QVector<Dataset>& datasets() {
    static const QVector<Dataset> catalog = read_catalog();
    return catalog;
}

QString recommended_value(const QJsonObject& parameter) {
    if (parameter.value("name") == QLatin1String("limit")) {
        const double lo = parameter.value("min").toDouble(1);
        const double hi = parameter.value("max").toDouble(std::max<double>(max_default_rows, lo));
        const double def = parameter.value("default").toDouble(50);
        return QString::number(static_cast<int>(std::clamp(std::min<double>(max_default_rows, def), lo, hi)));
    }
    return {};
}

ResearchRequest request_for(const Dataset& dataset, const Inputs& inputs) {
    const auto& catalog = datasets();
    const auto found =
        std::find_if(catalog.cbegin(), catalog.cend(), [&](const Dataset& item) { return item.path == dataset.path; });
    if (found == catalog.cend() || !found->file_type.isEmpty())
        return {{}, QStringLiteral("Choose a documented JSON dataset.")};
    // Resolve against our immutable catalog entry, even if a caller supplies a modified descriptor.
    QByteArray path = found->path.toUtf8();
    QList<QByteArray> query;
    for (const auto& p : found->parameters) {
        const QString name = p.value("name").toString();
        QString value = inputs.value(name).trimmed();
        if (value.isEmpty())
            value = recommended_value(p);
        if (value.isEmpty()) {
            if (p.value("required").toBool())
                return {{}, QStringLiteral("%1 is required.").arg(name)};
            continue;
        }
        const QString type = p.value("type").toString();
        const bool array = type == QLatin1String("array");
        const QString item_type = array ? p.value("items").toString() : type;
        const auto parts = array ? value.split(',') : QStringList{value};
        QList<QByteArray> encoded;
        for (const QString& part : parts) {
            const QString item = part.trimmed();
            const QString error =
                item.isEmpty() ? QStringLiteral("Remove empty list items.") : validate(item, item_type, p);
            if (!error.isEmpty())
                return {{}, QStringLiteral("%1: %2").arg(name, error)};
            encoded.append(QUrl::toPercentEncoding(item));
        }
        if (p.value("path").toBool())
            path.replace("{" + name.toUtf8() + "}", encoded.first());
        else {
            const QByteArray key = QUrl::toPercentEncoding(name) + '=';
            if (p.value("csv").toBool())
                query.append(key + encoded.join(','));
            else
                for (const auto& item : encoded)
                    query.append(key + item);
        }
    }
    if (path.contains('{') || path.contains('}'))
        return {{}, QStringLiteral("The documented path is missing a required value.")};
    QByteArray address = "https://api.unusualwhales.com" + path;
    if (!query.isEmpty())
        address += '?' + query.join('&');
    if (address.size() > 16384)
        return {{}, QStringLiteral("Shorten the request filters.")};
    return {QUrl::fromEncoded(address, QUrl::StrictMode), {}};
}

QJsonArray result_rows(const QJsonObject& response) {
    QJsonValue data = response.contains("data") ? response.value("data") : QJsonValue(response);
    if (data.isNull() || data.isUndefined() || (data.isObject() && data.toObject().isEmpty()))
        return {};
    const QJsonArray entries = data.isArray() ? data.toArray() : QJsonArray{data};
    QJsonArray rows;
    for (const auto& item : entries)
        rows.append(item.isObject() ? item.toObject() : QJsonObject{{QStringLiteral("value"), item}});
    return rows;
}

QStringList result_columns(const QJsonArray& rows) {
    QSet<QString> all;
    for (const auto& item : rows) {
        const auto row = item.toObject();
        for (auto it = row.begin(); it != row.end(); ++it)
            all.insert(it.key());
    }
    QStringList cols;
    // The common identifying columns should remain visible when responses are wide.
    for (const auto& key : {"ticker", "ticker_symbol", "symbol", "contract", "option_chain", "date", "time",
                            "timestamp", "expiry", "strike", "field", "type"})
        if (all.remove(QLatin1String(key)))
            cols.append(QLatin1String(key));
    QStringList remaining = all.values();
    remaining.sort();
    cols.append(remaining);
    return cols;
}

Inputs next_inputs(const Dataset& dataset, const Inputs& current, const QJsonObject& response) {
    if (response.value("has_more").isBool() && !response.value("has_more").toBool())
        return {};
    const QStringList args = names(dataset);
    Inputs next = current;
    const bool use_cursor =
        args.contains(QStringLiteral("cursor")) && (dataset.path != QLatin1String("/api/politics/fec/contributions") ||
                                                    current.value("aggregated") == QLatin1String("false"));
    if (use_cursor) {
        const auto envelope = response.value("cursor").toObject();
        if (envelope.value("has_more").isBool() && !envelope.value("has_more").toBool())
            return {};
        const auto token = response.contains("next_cursor") ? response.value("next_cursor") : envelope.value("next");
        if ((!token.isString() && !token.isDouble()) || text(token).isEmpty() ||
            text(token) == current.value(QStringLiteral("cursor")))
            return {};
        next.insert(QStringLiteral("cursor"), text(token));
        return next;
    }
    const auto data = response.value("data");
    if (!data.isArray() || data.toArray().isEmpty())
        return {};
    const int limit = current.value(QStringLiteral("limit")).toInt();
    if (limit > 0 && data.toArray().size() < limit && !response.value("has_more").toBool())
        return {};
    for (const auto& p : dataset.parameters) {
        const QString key = p.value("name").toString();
        if (key != "page" && key != "offset")
            continue;
        bool ok = false;
        const int initial = p.value("default").toInt(p.value("min").toInt(key == "page" ? 1 : 0));
        const int n = current.value(key, QString::number(initial)).toInt(&ok);
        const int step = key == "page" ? 1 : static_cast<int>(data.toArray().size());
        if (!ok || n > std::numeric_limits<int>::max() - step ||
            (p.contains("max") && n + step > p.value("max").toInt()))
            return {};
        next.insert(key, QString::number(n + step));
        return next;
    }
    return {};
}

QJsonArray sample_rows(const Dataset& d) {
    return d.personal ? QJsonArray{} : d.sample;
}

QJsonArray field_rows(const Dataset& dataset) {
    QJsonArray rows;
    for (auto it = dataset.fields.begin(); it != dataset.fields.end(); ++it)
        rows.append(QJsonObject{{"field", it.key()}, {"type", it.value()}});
    return rows;
}

} // namespace fincept::unusualwhales
