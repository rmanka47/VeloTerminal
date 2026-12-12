#pragma once

#include <QDateTime>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStringList>

#include <cmath>
#include <optional>

namespace fincept::marketdesk {

enum class Feature { Flow, Chain, Gamma };

inline QString endpoint(Feature feature) {
    switch (feature) {
        case Feature::Flow:
            return QStringLiteral("/api/option-trades/flow-alerts");
        case Feature::Chain:
            return QStringLiteral("/api/stock/{ticker}/option-contracts");
        case Feature::Gamma:
            return QStringLiteral("/api/stock/{ticker}/spot-exposures/strike");
    }
    return {};
}

inline QString feature_name(Feature feature) {
    switch (feature) {
        case Feature::Flow:
            return QStringLiteral("Flow alerts");
        case Feature::Chain:
            return QStringLiteral("Current option chain");
        case Feature::Gamma:
            return QStringLiteral("Gamma exposure by strike");
    }
    return {};
}

inline QDateTime instant(const QJsonValue& value) {
    const auto text = value.toString();
    static const QRegularExpression offset(QStringLiteral("(Z|[+-]\\d{2}:\\d{2})$"),
                                           QRegularExpression::CaseInsensitiveOption);
    if (!offset.match(text).hasMatch())
        return {};
    return QDateTime::fromString(text, Qt::ISODate).toUTC();
}

inline std::optional<double> number(const QJsonValue& value) {
    if (!value.isDouble() && !value.isString())
        return {};
    bool ok = false;
    const double n = value.toVariant().toDouble(&ok);
    if (!ok || !std::isfinite(n))
        return {};
    return n;
}

// The chain endpoint documents independently updating NBBO, trade and Greek
// values. A last_tape_time can date the IV of the trade, never the NBBO.
inline QDateTime observed_at(Feature feature, const QJsonObject& row) {
    switch (feature) {
        case Feature::Flow:
            return instant(row.value("created_at"));
        case Feature::Chain:
            return instant(row.value("quote_timestamp"));
        case Feature::Gamma:
            return instant(row.value("time"));
    }
    return {};
}

inline bool valid_contract(const QString& contract, const QString& ticker) {
    static const QRegularExpression pattern(QStringLiteral("^([A-Z][A-Z0-9.]{0,5})([0-9]{6})([CP])([0-9]{8})$"));
    const auto match = pattern.match(contract);
    return match.hasMatch() && match.captured(1) == ticker &&
           QDate::fromString("20" + match.captured(2), "yyyyMMdd").isValid() && match.captured(4).toInt() > 0;
}

inline bool usable_row(Feature feature, const QJsonObject& row, const QString& ticker) {
    if (feature == Feature::Flow)
        return row.value("ticker").toString() == ticker && !row.value("alert_rule").toString().isEmpty() &&
               observed_at(feature, row).isValid();
    if (feature == Feature::Gamma)
        return number(row.value("strike")).value_or(0) > 0 && number(row.value("call_gamma_oi")) &&
               number(row.value("put_gamma_oi")) && observed_at(feature, row).isValid();
    const auto bid = number(row.value("nbbo_bid")), ask = number(row.value("nbbo_ask"));
    return valid_contract(row.value("option_symbol").toString(), ticker) && bid && ask && *bid >= 0 && *ask > 0 &&
           *bid <= *ask;
}

struct Snapshot {
    QString provider, symbol;
    Feature feature = Feature::Flow;
    QDateTime received_utc;
    QJsonArray rows;
    QString check = QStringLiteral("UNVERIFIED"), reason;
    QDateTime latest, oldest;
    bool any_unstamped = false;
    bool sample = false;
};

inline Snapshot inspect(Feature feature, const QString& ticker, const QJsonObject& data, QDateTime received,
                        bool sample) {
    Snapshot result;
    result.provider = sample ? QStringLiteral("Local training fixture") : QStringLiteral("Unusual Whales");
    result.symbol = ticker;
    result.feature = feature;
    result.received_utc = received;
    result.sample = sample;
    if (!data.value("data").isArray()) {
        result.check = sample ? QStringLiteral("UNVERIFIED") : QStringLiteral("FAIL");
        result.reason = QStringLiteral("Unexpected response schema.");
        return result;
    }
    const auto input = data.value("data").toArray();
    for (auto value : input) {
        const auto row = value.toObject();
        if (!usable_row(feature, row, ticker))
            continue;
        result.rows.append(row);
        const auto time = observed_at(feature, row);
        if (!time.isValid() || time > received) {
            result.any_unstamped = true;
        } else {
            if (!result.latest.isValid() || time > result.latest)
                result.latest = time;
            if (!result.oldest.isValid() || time < result.oldest)
                result.oldest = time;
        }
    }
    if (input.isEmpty()) {
        result.reason = QStringLiteral("Endpoint returned no observations for this symbol. Coverage is unverified.");
    } else if (result.rows.isEmpty()) {
        result.check = sample ? QStringLiteral("UNVERIFIED") : QStringLiteral("FAIL");
        result.reason = QStringLiteral("No usable rows matched this symbol and feature.");
    } else {
        result.check = sample ? QStringLiteral("UNVERIFIED") : QStringLiteral("PASS");
        result.reason = QStringLiteral("%1 usable / %2 returned.").arg(result.rows.size()).arg(input.size());
        if (feature == Feature::Chain && result.any_unstamped)
            result.reason += QStringLiteral(" Quote age unverified.");
        if (sample)
            result.reason += QStringLiteral(" Local fixture only. Account permissions unverified.");
    }
    return result;
}

// Freshness describes observations, never account access. Current chain data
// without its own clock has unknown quote age, even moments after retrieval.
inline QString freshness(bool sample, const QDateTime& observed, const QDateTime& now, bool realtime_documented,
                         int max_age_seconds = 60) {
    if (sample)
        return QStringLiteral("SAMPLE");
    if (!observed.isValid() || !now.isValid() || observed > now || observed.msecsTo(now) > max_age_seconds * 1000LL)
        return QStringLiteral("STALE");
    return realtime_documented ? QStringLiteral("LIVE") : QStringLiteral("DELAYED");
}

inline QJsonObject fixture(Feature feature, const QString& ticker) {
    QFile file(QStringLiteral(":/unusual_whales/paper_chain.json"));
    QJsonArray rows;
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const auto book = QJsonDocument::fromJson(file.readAll()).object();
    if (book.value("data_class").toString() != "SAMPLE")
        return {};
    for (const auto value : book.value("data").toArray()) {
        auto row = value.toObject();
        const auto contract = row["option_symbol"].toString();
        if (!valid_contract(contract, ticker))
            continue;
        if (feature == Feature::Chain)
            rows.append(row);
        else if (feature == Feature::Flow && rows.isEmpty()) {
            rows.append(QJsonObject{{"ticker", ticker},
                                    {"alert_rule", "Training sweep"},
                                    {"option_chain", contract},
                                    {"total_premium", row["last_price"].toDouble() * 1000},
                                    {"total_size", 10},
                                    {"created_at", book.value("as_of")}});
        } else if (feature == Feature::Gamma && contract.at(contract.size() - 9) == 'C') {
            const double strike = contract.right(8).toInt() / 1000.0;
            // Per-strike examples only, never market-maker positioning.
            const int i = rows.size();
            rows.append(QJsonObject{{"strike", strike},
                                    {"call_gamma_oi", 23500 - 4500 * i},
                                    {"put_gamma_oi", -17900 - 1600 * i},
                                    {"time", book.value("as_of")}});
        }
    }
    return {{"data", rows}};
}
} // namespace fincept::marketdesk
