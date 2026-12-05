#include "services/unusual_whales/UnusualWhalesAccountActions.h"

#include <QDate>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>

namespace fincept::uwaccount {
namespace {
bool valid_id(const QString& id) {
    static const QRegularExpression uuid(QStringLiteral("^[0-9A-Fa-f]{8}(?:-[0-9A-Fa-f]{4}){3}-[0-9A-Fa-f]{12}$"));
    return uuid.match(id).hasMatch();
}

bool has_only(const QJsonObject& obj, const QStringList& keys) {
    for (auto it = obj.begin(); it != obj.end(); ++it)
        if (!keys.contains(it.key()))
            return false;
    return true;
}

bool nonempty(const QJsonValue& value) {
    return value.isString() && !value.toString().trimmed().isEmpty();
}

bool is_valid_stock(const QString& symbol) {
    // The provider determines whether a symbol has recent prices and is eligible for the watchlist.
    static const QRegularExpression re(QStringLiteral("^[A-Z0-9^$][A-Z0-9./^$:_-]*$"));
    return re.match(symbol).hasMatch();
}
bool is_valid_option(const QString& symbol) {
    // OCC symbol: root, YYMMDD, C/P, then strike in thousandths. Adjusted roots may end in a digit.
    static const QRegularExpression re(QStringLiteral("^[A-Z0-9.\\-]{1,6}([0-9]{6})[CP][0-9]{8}$"));
    const auto m = re.match(symbol);
    return m.hasMatch() &&
           QDate::fromString(QStringLiteral("20") + m.captured(1), QStringLiteral("yyyyMMdd")).isValid();
}
} // namespace

bool is_stock(Action a) {
    return a == Action::CreateStocks || a == Action::ReplaceStocks || a == Action::DeleteStocks ||
           a == Action::AddTickers || a == Action::RemoveTickers;
}
bool is_removal(Action a) {
    return a == Action::DeleteStocks || a == Action::DeleteOptions;
}
bool is_replacement(Action a) {
    return a == Action::ReplaceStocks || a == Action::ReplaceOptions;
}
bool needs_watchlist_id(Action a) {
    return is_replacement(a) || is_removal(a) || a == Action::AddTickers || a == Action::RemoveTickers;
}
bool names_watchlist(Action a) {
    return is_replacement(a) || a == Action::CreateStocks || a == Action::CreateOptions;
}
QStringList colors() {
    return {"green", "red", "yellow", "blue", "purple", "pink", "orange", "gray"};
}

Result<Request> prepare(Action action, const QString& raw_id, const QJsonObject& raw) {
    using ResultType = Result<Request>;
    if (QJsonDocument(raw).toJson(QJsonDocument::Compact).size() > 1024 * 1024)
        return ResultType::err("The request exceeds the supported size.");
    const QString id = raw_id.trimmed();
    QJsonObject body = raw;
    QString path;
    QByteArray verb;
    switch (action) {
        case Action::Alert: {
            if (!has_only(body, {"name", "noti_type", "config", "input", "status"}) || !nonempty(body.value("name")) ||
                !nonempty(body.value("noti_type")))
                return ResultType::err("Enter an alert name and a provider alert type.");
            if (body.contains("config") == body.contains("input") ||
                (body.contains("config") && !body.value("config").isObject()) ||
                (body.contains("input") && !nonempty(body.value("input"))))
                return ResultType::err("Choose a structured filter object or a non-empty query-language expression.");
            const QString status = body.value("status").toString();
            if (body.contains("status") && status != "active" && status != "paused" && status != "rate_limit")
                return ResultType::err("The alert status must be active, paused or rate_limit.");
            if (!id.isEmpty()) {
                if (!valid_id(id))
                    return ResultType::err("Enter a valid alert UUID to update its configuration.");
                body.insert("id", id);
            }
            path = QStringLiteral("/api/alerts/configuration");
            verb = "POST";
            break;
        }
        case Action::CreateStocks:
        case Action::ReplaceStocks:
        case Action::DeleteStocks:
        case Action::AddTickers:
        case Action::RemoveTickers:
        case Action::CreateOptions:
        case Action::ReplaceOptions:
        case Action::DeleteOptions: {
            if (needs_watchlist_id(action) ? !valid_id(id) : !id.isEmpty())
                return ResultType::err(
                    "Enter a valid watchlist UUID for an existing list, or leave the ID empty when creating one.");
            const bool stock = is_stock(action);
            path = stock ? QStringLiteral("/api/watchlists/stocks") : QStringLiteral("/api/watchlists/options");
            if (!id.isEmpty())
                path += QLatin1Char('/') + id;
            if (is_removal(action)) {
                if (!body.isEmpty())
                    return ResultType::err("Deleting a watchlist takes only the watchlist ID.");
                verb = "DELETE";
                break;
            }
            const QString field = stock ? QStringLiteral("tickers") : QStringLiteral("chains");
            if (names_watchlist(action)) {
                if (!has_only(body, {"name", field, "color"}) || !nonempty(body.value("name")))
                    return ResultType::err("Enter a watchlist name and its symbols.");
                if (body.contains("color") && !body.value("color").isNull() &&
                    !colors().contains(body.value("color").toString()))
                    return ResultType::err("Select one of the provider's watchlist colors.");
            } else if (!has_only(body, {field})) {
                return ResultType::err("Adding or removing tickers takes only the ticker list.");
            }
            if (!body.value(field).isArray() || (stock && body.value(field).toArray().isEmpty()))
                return ResultType::err("Supply the list of symbols. Stock watchlists require at least one ticker.");
            QJsonArray symbols;
            QSet<QString> seen;
            for (const auto& item : body.value(field).toArray()) {
                const QString symbol = item.toString().trimmed().toUpper();
                if (!item.isString() || !(stock ? is_valid_stock(symbol) : is_valid_option(symbol)))
                    return ResultType::err(stock ? "Enter valid ticker symbols."
                                                 : "Enter an OCC option symbol, such as AAPL261218C00250000.");
                if (!seen.contains(symbol)) {
                    symbols.append(symbol);
                    seen.insert(symbol);
                }
            }
            body.insert(field, symbols);
            verb = is_replacement(action) ? "PUT" : "POST";
            if (action == Action::AddTickers)
                path += QStringLiteral("/add-tickers");
            else if (action == Action::RemoveTickers)
                path += QStringLiteral("/remove-tickers");
            break;
        }
        default:
            return ResultType::err("Unrecognized account operation.");
    }
    return ResultType::ok(Request(QUrl(QStringLiteral("https://api.unusualwhales.com") + path), verb, body));
}
} // namespace fincept::uwaccount
