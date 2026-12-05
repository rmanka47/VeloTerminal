#include "services/unusual_whales/ChartOptionsStudies.h"

#include "services/quant_data/QuantDataAnalytics.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QMap>
#include <QRegularExpression>
#include <QSet>
#include <QTimeZone>
#include <QUrlQuery>

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <utility>

namespace fincept::uwstudies {
namespace {
struct Field {
    QString key;
    QString label;
};
struct Definition {
    Study study;
    QString path;
    QVector<Field> fields;
};

QString tr(const char* text) {
    return QCoreApplication::translate("ChartOptionsStudies", text);
}

const QVector<Definition>& definitions() {
    static const QVector<Field> premium{{"net_call_premium", tr("Net call premium")},
                                        {"net_put_premium", tr("Net put premium")}};
    static const QVector<Definition> values{
        {{"gex_oi", tr("GEX levels · open interest"), tr("Selected underlying · session snapshot"), tr("Price"), true},
         "/api/stock/%1/gex-levels",
         {}},
        {{"gex_vol", tr("GEX levels · directional volume"), tr("Selected underlying · session snapshot"), tr("Price"),
          true},
         "/api/stock/%1/gex-levels",
         {}},
        {{"net_premium", tr("Cumulative net options premium"), tr("Selected underlying · all expirations"), tr("USD")},
         "/api/stock/%1/net-prem-ticks",
         premium},
        {{"market_tide", tr("Market Tide"), tr("US options market · all tickers"), tr("USD")},
         "/api/market/market-tide",
         premium},
        {{"zero_dte", tr("0DTE net premium"), tr("US options market · same-day expirations"), tr("USD")},
         "/api/net-flow/expiry",
         premium},
        {{"weekly_flow", tr("Weekly net premium"), tr("US options market · weekly expirations"), tr("USD")},
         "/api/net-flow/expiry",
         premium},
        {{"etf_tide", tr("ETF Holdings Tide"), tr("Holdings of the selected ETF"), tr("USD")},
         "/api/market/%1/etf-tide",
         premium},
        {{"delta_flow", tr("Directional delta flow"), tr("Selected underlying · one-minute flow"), tr("Delta flow")},
         "/api/stock/%1/greek-flow",
         {{"dir_delta_flow", tr("Directional delta")}, {"otm_dir_delta_flow", tr("Out-of-the-money delta")}}},
        {{"vega_flow", tr("Directional vega flow"), tr("Selected underlying · one-minute flow"), tr("Vega flow")},
         "/api/stock/%1/greek-flow",
         {{"dir_vega_flow", tr("Directional vega")}, {"otm_dir_vega_flow", tr("Out-of-the-money vega")}}},
        {{"nope", tr("Net Options Pricing Effect (NOPE)"), tr("Selected underlying · one-minute ratios"), tr("Ratio")},
         "/api/stock/%1/nope",
         {{"nope", tr("NOPE")}, {"nope_fill", tr("NOPE at fill")}}}};
    return values;
}

const Definition* definition(const QString& id) {
    for (const auto& d : definitions()) {
        if (d.study.id == id)
            return &d;
    }
    return nullptr;
}

const QTimeZone& eastern() {
    static const QTimeZone ny("America/New_York");
    return ny;
}

QString symbol(const Query& q) {
    return q.ticker.trimmed().toUpper();
}

QString basis(const Query& q) {
    return q.id == QLatin1String("gex_oi") ? QStringLiteral("oi") : QStringLiteral("vol");
}

QString expiration(const Query& q) {
    return q.id == QLatin1String("zero_dte") ? QStringLiteral("zero_dte") : QStringLiteral("weekly");
}

Result fail(const QString& e) {
    return {{}, {}, {}, e};
}

QString date_text(const Query& q) {
    return q.session.toString(Qt::ISODate);
}

std::optional<double> number(const QJsonValue& v) {
    bool ok = v.isDouble();
    const double x = v.isString() ? v.toString().toDouble(&ok) : v.toDouble();
    if (ok && std::isfinite(x))
        return x;
    return {};
}

QDateTime timestamp(const QJsonValue& value) {
    QString raw = value.toString();
    if (raw.size() > 10 && raw.at(10) == QLatin1Char(' '))
        raw[10] = QLatin1Char('T');
    static const QRegularExpression zone(QStringLiteral("(?:[Zz]|[+-][0-9]{2}:[0-9]{2})$"));
    if (!zone.match(raw).hasMatch())
        return {};
    return QDateTime::fromString(raw, Qt::ISODateWithMs).toTimeZone(eastern());
}

bool wrong_identity(const QJsonObject& row, const Query& q) {
    if (row.contains("date") && row.value("date").toString() != date_text(q))
        return true;
    return row.contains("ticker") && row.value("ticker").toString().toUpper() != symbol(q);
}

Result snapshot(const Query& q, const QJsonObject& data) {
    if (data.isEmpty())
        return fail(tr("No GEX snapshot was returned for this session."));
    if (data.value("date").toString() != date_text(q) || wrong_identity(data, q) ||
        data.value("source").toString() != basis(q))
        return fail(tr("The GEX snapshot does not match the selected session, symbol or exposure basis."));
    Result result;
    result.as_of = timestamp(data.value("time"));
    if (!result.as_of.isValid() || result.as_of.date() != q.session)
        return fail(tr("The GEX snapshot has no matching calculation time."));
    const QVector<Field> fields{{"call_wall", tr("Call wall")},
                                {"put_wall", tr("Put wall")},
                                {"gamma_flip", tr("Gamma flip")},
                                {"gamma_magnet", tr("Gamma magnet")}};
    QSet<double> flips;
    for (const auto& f : fields) {
        auto val = data.value(f.key);
        if (val.isUndefined() || val.isNull())
            continue;
        const auto v = number(val);
        if (!v || *v <= 0)
            return fail(tr("The provider returned an invalid GEX price level."));
        result.levels.append({f.label, *v});
        if (f.key == QLatin1String("gamma_flip"))
            flips.insert(*v);
    }
    const auto nearby = data.value("nearby_flips");
    if (!nearby.isNull() && !nearby.isUndefined() && !nearby.isArray())
        return fail(tr("The provider returned an invalid nearby-flips list."));
    if (nearby.toArray().size() > 5)
        return fail(tr("The nearby-flips list exceeds the documented five levels."));
    int ordinal = 0;
    for (const auto v : nearby.toArray()) {
        const auto px = number(v);
        if (!px || *px <= 0)
            return fail(tr("The provider returned an invalid nearby flip price."));
        if (!flips.contains(*px)) {
            result.levels.append({tr("Nearby flip %1").arg(++ordinal), *px});
            flips.insert(*px);
        }
    }
    if (result.levels.isEmpty())
        return fail(tr("Unusual Whales reported no price levels for this session."));
    return result;
}

void append_minute(Series& series, qint64 epoch, double value) {
    // These endpoints default to minute observations. Keep an absent interval visible as a gap.
    if (!series.points.isEmpty() && epoch - static_cast<qint64>(series.points.last().x()) > 60000) {
        series.points.append({series.points.last().x() + 60000, std::numeric_limits<double>::quiet_NaN()});
    }
    series.points.append({static_cast<double>(epoch), value});
}

Result ticker_premium(const Query& q, const QJsonObject& payload) {
    const auto page = quantdata::parse_analytics(quantdata::AnalyticsKind::Drift, {symbol(q), q.session, {}}, payload);
    if (!page.error.isEmpty())
        return fail(page.error);
    if (page.drift.isEmpty())
        return fail(tr("No net premium was returned for this session."));
    Result result;
    result.series = {{tr("Cumulative net call premium"), {}}, {tr("Cumulative net put premium"), {}}};
    for (const auto& row : page.drift) {
        const auto t = row.time.toMSecsSinceEpoch();
        append_minute(result.series[0], t, row.calls);
        append_minute(result.series[1], t, row.puts);
    }
    result.as_of = page.as_of;
    return result;
}

Result observations(const Query& q, const Definition& d, const QJsonArray& rows) {
    QMap<qint64, QJsonObject> ordered;
    for (const auto v : rows) {
        const auto row = v.toObject();
        const QDateTime time = timestamp(row.value("timestamp"));
        if (!time.isValid() || time.date() != q.session || wrong_identity(row, q))
            return fail(tr("The options study contains an unmatched timestamp, session or ticker."));
        const auto t = time.toMSecsSinceEpoch();
        if (ordered.contains(t))
            return fail(tr("The options study contains a duplicate observation time."));
        ordered.insert(t, row);
    }

    Result result;
    for (const auto& f : d.fields) {
        Series series{f.label, {}};
        bool found = false;
        for (auto it = ordered.cbegin(); it != ordered.cend(); ++it) {
            const auto val = it->value(f.key);
            const auto x = number(val);
            if (!x && !val.isNull() && !val.isUndefined())
                return fail(tr("Unusual Whales returned a nonnumeric value for %1.").arg(f.label));
            append_minute(series, it.key(), x.value_or(std::numeric_limits<double>::quiet_NaN()));
            found |= x.has_value();
        }
        if (found)
            result.series.append(std::move(series));
    }
    if (result.series.isEmpty())
        return fail(tr("No reported study values for the selected trading session."));
    result.as_of = QDateTime::fromMSecsSinceEpoch(ordered.lastKey(), eastern());
    return result;
}

bool exact_filter(const QJsonObject& root, const QString& key, const QString& value) {
    return root.value(key).toArray() == QJsonArray{value};
}

Result expiry_tide(const Query& q, const Definition& d, const QJsonObject& payload) {
    if (payload.value("date").toString() != date_text(q) || !exact_filter(payload, "expiration", expiration(q)) ||
        !exact_filter(payload, "moneyness", "all") || !exact_filter(payload, "tide_type", "all"))
        return fail(tr("The market-flow response does not match the requested session and expiration category."));
    const auto groups = payload.value("data").toArray();
    if (groups.isEmpty())
        return fail(tr("No market flow was returned for this session and expiration category."));
    const auto group = groups.first().toObject();
    if (groups.size() != 1 || group.value("tide_type") != QLatin1String("all") ||
        group.value("moneyness") != QLatin1String("all") || !group.value("data").isArray())
        return fail(tr("The provider returned a different market-flow grouping."));
    return observations(q, d, group.value("data").toArray());
}
} // namespace

const QVector<Study>& registry() {
    static const QVector<Study> studies = [] {
        QVector<Study> values;
        for (const auto& d : definitions())
            values.append(d.study);
        return values;
    }();
    return studies;
}

QString validate(const Query& q) {
    const auto* d = definition(q.id);
    if (!d)
        return tr("Choose a documented Unusual Whales options study.");
    if (!q.session.isValid())
        return tr("Choose a valid US trading session for this study.");
    if (d->path.contains("%1")) {
        static const QRegularExpression ticker(QStringLiteral("^[A-Z][A-Z0-9.-]{0,31}$"));
        if (!ticker.match(symbol(q)).hasMatch())
            return tr("Enter one US optionable ticker or index for this study.");
    }
    return {};
}

QUrl endpoint(const Query& q) {
    if (!validate(q).isEmpty())
        return {};
    const auto& d = *definition(q.id);
    QString path = d.path;
    path.replace("%1", symbol(q));
    QUrl url("https://api.unusualwhales.com" + path);
    QUrlQuery params;
    params.addQueryItem("date", date_text(q));
    if (d.study.price_overlay)
        params.addQueryItem("source", basis(q));
    if (q.id == "zero_dte" || q.id == "weekly_flow") {
        params.addQueryItem("expiration", expiration(q));
        params.addQueryItem("tide_type", "all");
        params.addQueryItem("moneyness", "all");
    }
    url.setQuery(params);
    return url;
}

Result parse(const Query& q, const QJsonObject& payload) {
    const auto error = validate(q);
    if (!error.isEmpty())
        return fail(error);
    const auto& d = *definition(q.id);
    if (d.study.price_overlay)
        return snapshot(q, payload.value("data").toObject());
    if (q.id == "net_premium")
        return ticker_premium(q, payload);
    if (!payload.value("data").isArray())
        return fail(tr("Unusual Whales did not return the expected observations."));
    if (q.id == "zero_dte" || q.id == "weekly_flow")
        return expiry_tide(q, d, payload);
    return observations(q, d, payload.value("data").toArray());
}

Result sample(const Query& q) {
    const auto error = validate(q);
    if (!error.isEmpty())
        return fail(error);
    if (q.session.dayOfWeek() > Qt::Friday)
        return fail(tr("Fictional options examples are available on weekdays."));
    const auto& d = *definition(q.id);
    const auto start = QDateTime(q.session, QTime(9, 30), eastern());
    const auto ticker = symbol(q);
    static const QMap<QString, double> spot{{"SPY", 597}, {"QQQ", 500}, {"SPX", 5970}, {"NDX", 20000}};
    if (d.path.contains("%1") && !spot.contains(ticker))
        return fail(tr("Fictional ticker studies are available for SPY, QQQ, SPX and NDX."));
    if (d.study.price_overlay) {
        const double px = spot.value(ticker);
        const double band = px * (q.id == "gex_oi" ? .006 : .009);
        QJsonObject levels{{"date", date_text(q)},
                           {"source", basis(q)},
                           {"time", start.addSecs(150 * 60).toUTC().toString(Qt::ISODate)},
                           {"call_wall", px + band},
                           {"put_wall", px - band},
                           {"gamma_flip", px - .3 * band},
                           {"gamma_magnet", px + .5 * band},
                           {"nearby_flips", QJsonArray{px - .3 * band, px + .8 * band}}};
        return parse(q, {{"data", levels}});
    }
    if (q.id == "etf_tide" && ticker != "SPY" && ticker != "QQQ")
        return fail(tr("Fictional ETF holdings examples are available for SPY and QQQ."));
    QJsonArray rows;
    for (int i = 0; i < 390; ++i) {
        const auto t = start.addSecs(60 * i).toUTC().toString(Qt::ISODate);
        const double wave = std::sin(i * .055) + .35 * std::cos(i * .147);
        QJsonObject row{{"date", date_text(q)}};
        if (q.id == "net_premium") {
            row.insert("tape_time", t);
            row.insert("net_call_premium", std::round(8300 * (wave + .18)));
            row.insert("net_put_premium", std::round(6000 * (wave - .42)));
        } else {
            row.insert("timestamp", t);
            double scale = 125000;
            if (q.id == "nope")
                scale = .004;
            else if (q.id == "vega_flow")
                scale = 4000;
            else if (q.id == "zero_dte")
                scale = 68000;
            else if (q.id == "weekly_flow")
                scale = 45000;
            for (qsizetype field = 0; field < d.fields.size(); ++field)
                row.insert(d.fields[field].key, scale * (wave + (field == 0 ? .6 : -.38) * std::sin(i * .021 + .8)));
        }
        rows.append(row);
    }
    if (q.id == "zero_dte" || q.id == "weekly_flow") {
        const QJsonObject group{{"tide_type", "all"}, {"moneyness", "all"}, {"data", rows}};
        return parse(q, {{"date", date_text(q)},
                         {"expiration", QJsonArray{expiration(q)}},
                         {"tide_type", QJsonArray{"all"}},
                         {"moneyness", QJsonArray{"all"}},
                         {"data", QJsonArray{group}}});
    }
    return parse(q, {{"data", rows}});
}

} // namespace fincept::uwstudies
