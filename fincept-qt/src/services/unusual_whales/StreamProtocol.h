#pragma once

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStringList>

namespace fincept::unusualwhales::stream {

// Market channels and subscription forms from https://api.unusualwhales.com/docs/websocket .
inline QStringList channels() {
    return {QStringLiteral("flow-alerts"),
            QStringLiteral("option_trades:TICKER"),
            QStringLiteral("option_trades"),
            QStringLiteral("futures:TICKER"),
            QStringLiteral("futures_trades"),
            QStringLiteral("futures_blocks:SYMBOL"),
            QStringLiteral("futures_blocks"),
            QStringLiteral("net_flow:TICKER"),
            QStringLiteral("gex_strike:TICKER"),
            QStringLiteral("gex_strike_expiry:TICKER"),
            QStringLiteral("gex:TICKER"),
            QStringLiteral("price:TICKER"),
            QStringLiteral("quotes:TICKER"),
            QStringLiteral("market_tide"),
            QStringLiteral("otm_market_tide"),
            QStringLiteral("interval_flow"),
            QStringLiteral("greek_flow:TICKER"),
            QStringLiteral("greek_flow_expiry:TICKER"),
            QStringLiteral("periscope:TICKER"),
            QStringLiteral("greeks:TICKER"),
            QStringLiteral("iv_term_structure:TICKER"),
            QStringLiteral("interpolated_iv:TICKER"),
            QStringLiteral("risk_reversal_skew"),
            QStringLiteral("off_lit_trades"),
            QStringLiteral("lit_trades"),
            QStringLiteral("news"),
            QStringLiteral("trading_halts"),
            QStringLiteral("stock_screener"),
            QStringLiteral("contract_screener"),
            QStringLiteral("ta_1d_live:TICKER"),
            QStringLiteral("custom_alerts"),
            QStringLiteral("price"),
            QStringLiteral("quotes"),
            QStringLiteral("gex"),
            QStringLiteral("gex_strike"),
            QStringLiteral("gex_strike_expiry"),
            QStringLiteral("periscope"),
            QStringLiteral("greeks"),
            QStringLiteral("greek_flow"),
            QStringLiteral("greek_flow_expiry"),
            QStringLiteral("iv_term_structure"),
            QStringLiteral("interpolated_iv"),
            QStringLiteral("sec:filings"),
            QStringLiteral("sec:insider_trades"),
            QStringLiteral("sec:13f_alerts"),
            QStringLiteral("sec:13f_filings"),
            QStringLiteral("sec:13dg_filings"),
            QStringLiteral("sec:company_reports"),
            QStringLiteral("sec:497_filings")};
}

inline bool needs_symbol(const QString& channel) {
    return channel.endsWith(QLatin1String(":TICKER")) || channel.endsWith(QLatin1String(":SYMBOL"));
}

inline QString resolve(const QString& channel, const QString& symbol) {
    if (!channels().contains(channel))
        return {};
    if (!needs_symbol(channel))
        return channel;
    QString clean = symbol.trimmed();
    if (channel == QLatin1String("futures_blocks:SYMBOL")) {
        // CME spread/strategy identifiers can be case-sensitive and contain a colon or space.
        static const QRegularExpression cme_symbol(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9.:_ /-]{0,39}$"));
        if (!cme_symbol.match(clean).hasMatch())
            return {};
    } else {
        clean = clean.toUpper();
        static const QRegularExpression ticker(QStringLiteral("^[A-Z0-9][A-Z0-9._/-]{0,39}$"));
        static const QRegularExpression contract(QStringLiteral("^[A-Z0-9]{1,15}[FGHJKMNQUVXZ][0-9]{1,4}$"));
        const bool futures = channel == QLatin1String("futures:TICKER");
        if (!(futures ? contract : ticker).match(clean).hasMatch())
            return {};
    }
    return channel.section(QLatin1Char(':'), 0, 0) + QLatin1Char(':') + clean;
}

enum class Kind { Ignore, Joined, Rejected, Event };
struct Frame {
    Kind kind = Kind::Ignore;
    QJsonValue payload;
};

inline Frame decode(const QByteArray& bytes, const QString& channel) {
    const QJsonArray frame = QJsonDocument::fromJson(bytes).array();
    if (frame.size() != 2 || frame.first().toString() != channel || channel.isEmpty())
        return {};
    const auto value = frame.at(1);
    const auto obj = value.toObject();
    if (obj.contains(QStringLiteral("status")) &&
        (obj.contains(QStringLiteral("response")) ||
         obj.value(QStringLiteral("status")).toString() == QLatin1String("error"))) {
        return {obj.value(QStringLiteral("status")).toString() == QLatin1String("ok") ? Kind::Joined : Kind::Rejected,
                {}};
    }
    if (!value.isArray() && !value.isObject())
        return {};
    return {Kind::Event, value};
}

inline QByteArray join(const QString& channel) {
    return QJsonDocument(QJsonObject{{"channel", channel}, {"msg_type", "join"}}).toJson(QJsonDocument::Compact);
}
} // namespace fincept::unusualwhales::stream
