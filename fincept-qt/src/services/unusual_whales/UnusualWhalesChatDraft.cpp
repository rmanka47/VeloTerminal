#include "services/unusual_whales/UnusualWhalesChatDraft.h"

#include <QCoreApplication>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>

#include <cmath>

namespace fincept::unusualwhales {
namespace {

QString tr(const char* text) {
    return QCoreApplication::translate("UnusualWhalesChatDraft", text);
}

bool identifier_field(const QString& key) {
    static const QSet<QString> keys{"ticker",   "ticker_symbol", "ticker_symbol[]", "symbol",     "underlying_symbol",
                                    "contract", "option_chain",  "option_symbol",   "sector",     "type",
                                    "side",     "interval",      "timeframe",       "asset_type", "issue_type",
                                    "exchange"};
    return keys.contains(key);
}

bool date_field(const QString& key) {
    static const QSet<QString> keys{"date",          "market_date", "time",         "timestamp", "start",
                                    "end",           "created_at",  "tape_time",    "expiry",    "expiration",
                                    "expirations[]", "expires",     "reported_date"};
    return keys.contains(key);
}

QJsonValue market_value(const QString& key, const QJsonValue& value) {
    // Catalogs span many feeds. Do not copy free text, nested payloads, account identifiers or addresses to chat.
    static const QRegularExpression private_field(
        QStringLiteral("(^|_)(access|address|auth|client|contact|cookie|email|hash|id|key|password|secret|session|"
                       "signature|token|tokens|url|user|wallet)($|_)"),
        QRegularExpression::CaseInsensitiveOption);
    if (private_field.match(key).hasMatch())
        return QJsonValue::Undefined;
    if (value.isBool() || (value.isDouble() && std::isfinite(value.toDouble())))
        return value;
    if (!value.isString())
        return QJsonValue::Undefined;
    const QString input = value.toString().trimmed();
    if (input.isEmpty() || input.size() > 48)
        return QJsonValue::Undefined;
    if (date_field(key)) {
        static const QRegularExpression date(QStringLiteral(
            R"(^\d{4}-\d{2}-\d{2}(?:[T ]\d{2}:\d{2}(?::\d{2}(?:\.\d{1,9})?)?(?:Z|[+-]\d{2}:?\d{2})?)?$)"));
        if (date.match(input).hasMatch())
            return input;
    }
    if (identifier_field(key)) {
        static const QRegularExpression symbol(QStringLiteral(R"(^[A-Za-z0-9][A-Za-z0-9.=_/-]{0,21}$)"));
        if (symbol.match(input).hasMatch())
            return input;
    }
    static const QRegularExpression decimal(QStringLiteral(R"(^[+-]?(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?$)"));
    if (decimal.match(input).hasMatch())
        return input;
    return QJsonValue::Undefined;
}

} // namespace

QString row_chat_draft(const Dataset& dataset, const Inputs& applied_inputs, const QJsonObject& row, bool sample,
                       const QDateTime& retrieved_at) {
    if (dataset.personal)
        return {};
    // Wide exposure responses often have dozens of columns. Keep the ticker, time and commonly compared fields first.
    QStringList keys{"ticker",
                     "ticker_symbol",
                     "symbol",
                     "contract",
                     "option_chain",
                     "date",
                     "time",
                     "tape_time",
                     "timestamp",
                     "created_at",
                     "start",
                     "end",
                     "expiry",
                     "strike",
                     "type",
                     "price",
                     "underlying_price",
                     "open",
                     "high",
                     "low",
                     "close",
                     "net_call_premium",
                     "net_put_premium",
                     "total_premium",
                     "total_size",
                     "call_gamma_oi",
                     "put_gamma_oi",
                     "open_interest",
                     "volume"};
    keys.append(dataset.fields.keys());
    QJsonObject excerpt;
    for (const auto& key : keys) {
        if (excerpt.size() == 24)
            break;
        if (!dataset.fields.contains(key) || excerpt.contains(key))
            continue;
        const auto value = market_value(key, row.value(key));
        if (!value.isUndefined())
            excerpt.insert(key, value);
    }
    if (excerpt.isEmpty())
        return {};

    QStringList lines{
        tr("Explain what this Unusual Whales row measures and which comparisons would help me interpret it."),
        QString(), tr("Dataset — %1").arg(dataset.title),
        sample ? tr("Fictional sample from Velo Terminal") : tr("Source — Unusual Whales API"),
        tr("Endpoint — %1").arg(dataset.path)};
    if (!sample) {
        if (retrieved_at.isValid())
            lines << tr("Retrieved %1 (UTC)").arg(retrieved_at.toUTC().toString(Qt::ISODate));
        for (auto it = applied_inputs.cbegin(); it != applied_inputs.cend(); ++it) {
            if (!identifier_field(it.key()) && !date_field(it.key()))
                continue;
            const auto value = market_value(it.key(), it.value());
            if (value.isString())
                lines << QStringLiteral("%1 = %2").arg(it.key(), value.toString());
        }
    }
    lines << tr("Selected row (%1 of %2 fields)").arg(excerpt.size()).arg(row.size())
          << QString::fromUtf8(QJsonDocument(excerpt).toJson(QJsonDocument::Indented)).trimmed();
    return lines.join(QLatin1Char('\n'));
}

} // namespace fincept::unusualwhales
