#include "screens/fno/UnusualWhalesFutures.h"

#include <QJsonArray>
#include <QMap>
#include <QRegularExpression>
#include <QSet>
#include <QTimeZone>
#include <QUrlQuery>

#include <algorithm>
#include <cmath>
#include <optional>

namespace fincept::screens::fno::uwfutures {
namespace {
bool valid_product(const QString& product) {
    return product == QLatin1String("ES") || product == QLatin1String("NQ");
}

bool dated_symbol(const QString& product, const QString& symbol) {
    // Dated, outright CME equity-index contracts. Do not accept a spread, a micro or a generic continuous ticker.
    static const QRegularExpression outright(QStringLiteral("^(ES|NQ)[HMUZ](?:[0-9]{1,2}|[0-9]{4})$"));
    return valid_product(product) && symbol.startsWith(product) && outright.match(symbol).hasMatch();
}

std::optional<double> positive_price(const QJsonValue& raw) {
    bool ok = false;
    double value = raw.isString() ? raw.toString().toDouble(&ok) : raw.toDouble();
    if ((!raw.isDouble() && !ok) || !std::isfinite(value) || value <= 0.)
        return std::nullopt;
    return value;
}

QDateTime timestamp(const QJsonValue& value) {
    // Never interpret a zone-less API timestamp in the computer's preferred timezone.
    const QDateTime dt = QDateTime::fromString(value.toString(), Qt::ISODateWithMs);
    return dt.isValid() && dt.timeSpec() != Qt::LocalTime ? dt : QDateTime{};
}
} // namespace

QUrl contracts_url(const QString& product) {
    if (!valid_product(product))
        return {};
    QUrl url(QStringLiteral("https://api.unusualwhales.com/api/futures/contracts"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("q"), product);
    query.addQueryItem(QStringLiteral("days"), QStringLiteral("3"));
    url.setQuery(query);
    return url;
}

QUrl candles_url(const QString& product, const QString& symbol) {
    if (!dated_symbol(product, symbol))
        return {};
    return QUrl(
        QStringLiteral("https://api.unusualwhales.com/api/futures/%1/candles?interval=5m&range=5d").arg(symbol));
}

Result<QVector<Contract>> parse_contracts(const QJsonObject& reply, const QString& product, const QDate& active_on) {
    using Parsed = Result<QVector<Contract>>;
    if (!valid_product(product) || !active_on.isValid() || !reply.value("data").isArray())
        return Parsed::err("Unusual Whales returned an invalid futures contracts list.");
    QVector<Contract> contracts;
    QSet<QString> seen;
    for (const auto& value : reply.value("data").toArray()) {
        const QJsonObject row = value.toObject();
        const QString symbol = row.value("name").toString();
        const auto expiry = QDate::fromString(row.value("expiry").toString(), Qt::ISODate);
        if (row.value("product").toString() != product || !dated_symbol(product, symbol) || seen.contains(symbol) ||
            !row.value("is_spread").isBool() || row.value("is_spread").toBool() || !expiry.isValid() ||
            expiry < active_on)
            continue;
        // ES and NQ expiry months are March, June, September and December.
        const QString month_codes = QStringLiteral("HMUZ");
        const int month = (month_codes.indexOf(symbol.at(2)) + 1) * 3;
        if (expiry.month() != month || !QString::number(expiry.year()).endsWith(symbol.mid(3)))
            continue;
        const QString unit = row.value("unit_of_measure").toString().trimmed().toUpper();
        if (!unit.isEmpty() && unit != QLatin1String("IPNT"))
            continue;
        contracts.append({symbol, expiry});
        seen.insert(symbol);
    }
    return Parsed::ok(std::move(contracts));
}

Result<QVector<services::HistoryPoint>> parse_candles(const QJsonObject& reply, const QDate& equity_session) {
    using Parsed = Result<QVector<services::HistoryPoint>>;
    if (!equity_session.isValid() || !reply.value("data").isArray())
        return Parsed::err("Unusual Whales returned an invalid futures candles response.");
    static const QTimeZone eastern("America/New_York");
    QMap<qint64, services::HistoryPoint> candles;
    for (const auto& value : reply.value("data").toArray()) {
        const QJsonObject row = value.toObject();
        const QDateTime start = timestamp(row.value("start"));
        if (!start.isValid())
            return Parsed::err("Unusual Whales returned a candle without a zoned start time.");
        if (start.toTimeZone(eastern).date() != equity_session)
            continue;
        if (row.contains("date")) {
            const QDate cme_date = QDate::fromString(row.value("date").toString(), Qt::ISODate);
            if (!cme_date.isValid())
                return Parsed::err("Unusual Whales returned an invalid CME trading date.");
            if (cme_date != equity_session)
                continue;
        }
        const QDateTime end = timestamp(row.value("end"));
        const qint64 duration_ms = start.msecsTo(end);
        if (!end.isValid() || start.toMSecsSinceEpoch() % 300000 != 0 || duration_ms < 299000 || duration_ms > 300000)
            return Parsed::err("Unusual Whales returned a candle outside the requested five-minute interval.");
        const auto o = positive_price(row.value("o")), h = positive_price(row.value("h")),
                   l = positive_price(row.value("l")), c = positive_price(row.value("c"));
        if (!o || !h || !l || !c || *l > std::min(*o, *c) || *h < std::max(*o, *c))
            return Parsed::err("Unusual Whales returned inconsistent futures candle prices.");
        // These fields are OHLC prices. A contract multiplier converts price P&L to dollars, never to index points.
        services::HistoryPoint bar;
        bar.timestamp = start.toSecsSinceEpoch();
        bar.open = *o;
        bar.high = *h;
        bar.low = *l;
        bar.close = *c;
        const auto found = candles.constFind(bar.timestamp);
        if (found != candles.cend() &&
            (found->open != bar.open || found->high != bar.high || found->low != bar.low || found->close != bar.close))
            return Parsed::err("Unusual Whales returned different prices for the same futures candle.");
        candles.insert(bar.timestamp, bar);
    }
    return Parsed::ok(candles.values());
}
} // namespace fincept::screens::fno::uwfutures
