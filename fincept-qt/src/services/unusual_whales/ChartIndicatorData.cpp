#include "services/unusual_whales/ChartIndicatorData.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QJsonArray>
#include <QMap>
#include <QRegularExpression>
#include <QSet>
#include <QTimeZone>
#include <QUrlQuery>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>

namespace fincept::uwindicators {
namespace {
QString message(const char* s) {
    return QCoreApplication::translate("UnusualWhalesIndicators", s);
}
const QTimeZone& eastern() {
    static const QTimeZone zone("America/New_York");
    return zone;
}
const IndicatorSpec* spec_for(const QString& function) {
    const auto name = function.trimmed().toUpper();
    const auto& all = registry();
    auto it = std::find_if(all.cbegin(), all.cend(), [&](const auto& spec) { return spec.function == name; });
    return it == all.cend() ? nullptr : &*it;
}
QString ticker(const Query& q) {
    return q.ticker.trimmed().toUpper();
}
QString month_for(const Query& q) {
    return q.session.isValid() ? q.session.toString("yyyy-MM") : q.month;
}
QString validate_axis(const Query& q) {
    static const QRegularExpression stock("^[A-Z0-9][A-Z0-9.\\-]{0,31}$");
    if (!stock.match(ticker(q)).hasMatch())
        return message("Enter a stock or ETF ticker, or a supported cash index.");
    if (!intervals().contains(q.interval))
        return message("Choose one of the provider's chart intervals.");
    if (is_intraday(q.interval) && !q.month.isEmpty()) {
        const auto date = QDate::fromString(q.month + "-01", Qt::ISODate);
        if (!date.isValid() || date.toString("yyyy-MM") != q.month)
            return message("The intraday month must use YYYY-MM.");
        if (q.session.isValid() && q.session.toString("yyyy-MM") != q.month)
            return message("The selected session and intraday month must match.");
    }
    return {};
}
// The personal Basic tier advertises a rolling two-year history.
QDate today_eastern() {
    return QDateTime::currentDateTimeUtc().toTimeZone(eastern()).date();
}
bool outside_live_history(const Query& q) {
    const auto today = today_eastern();
    if (q.session.isValid())
        return q.session < today.addYears(-2) || q.session > today;
    if (is_intraday(q.interval) && !q.month.isEmpty()) {
        const auto start = QDate::fromString(q.month + "-01", Qt::ISODate);
        return start > today || start.addMonths(1).addDays(-1) < today.addYears(-2);
    }
    return false;
}
std::optional<double> numeric(const QJsonValue& v) {
    bool ok = v.isDouble();
    const double number = ok ? v.toDouble() : v.toString().toDouble(&ok);
    if (ok && std::isfinite(number))
        return number;
    return {};
}
bool matches(const QJsonObject& row, const QString& key, const QString& expected) {
    return !row.contains(key) || row.value(key).toString().compare(expected, Qt::CaseInsensitive) == 0;
}
QDate period_start(QDate d, const QString& interval) {
    if (interval == "weekly")
        return d.addDays(1 - d.dayOfWeek());
    if (interval == "monthly")
        return QDate(d.year(), d.month(), 1);
    return d;
}
struct Stamp {
    qint64 ms;
    QDate date;
};
std::optional<Stamp> stamp(QString raw, const QString& interval, bool ohlc) {
    if (!is_intraday(interval)) {
        const auto date = QDate::fromString(raw, Qt::ISODate);
        if (!date.isValid() || raw != date.toString(Qt::ISODate))
            return {};
        return Stamp{period_start(date, interval).startOfDay(QTimeZone::UTC).toMSecsSinceEpoch(), date};
    }
    // Date-only indicator rows do not identify a one- or five-minute bucket.
    if (raw.size() < 16)
        return {};
    if (raw.at(10) == QLatin1Char(' '))
        raw[10] = QLatin1Char('T');
    static const QRegularExpression offset("(?:Z|[+-][0-9]{2}:[0-9]{2})$", QRegularExpression::CaseInsensitiveOption);
    const bool zoned = offset.match(raw).hasMatch();
    auto dt = QDateTime::fromString(zoned ? raw : raw + "Z", Qt::ISODateWithMs);
    if (!dt.isValid())
        return {};
    if (!zoned && !ohlc)
        dt = QDateTime(dt.date(), dt.time(), eastern()); // US market-clock chart
    if (!dt.isValid())
        return {};
    return Stamp{dt.toMSecsSinceEpoch(), dt.toTimeZone(eastern()).date()};
}
bool within(const Query& q, const QDate& d) {
    if (is_intraday(q.interval)) {
        if (q.session.isValid())
            return d == q.session;
        return q.month.isEmpty() || d.toString("yyyy-MM") == q.month;
    }
    return !q.session.isValid() || d <= q.session;
}
Result fail(const QString& why) {
    return {{}, why};
}
const double missing = std::numeric_limits<double>::quiet_NaN();
struct FixtureLine {
    const char* function;
    const char* label;
    std::array<double, 78> values;
};
const FixtureLine data[] = {
#include "ChartIndicatorSamples.inc"
};
const FixtureLine& price_line(const QString& field) {
    for (const auto& line : data)
        if (QLatin1String(line.function) == QLatin1String("_price") && QLatin1String(line.label) == field)
            return line;
    return data[0]; // close is first
}
double sample_scale(const Query& q) {
    const auto symbol = ticker(q);
    if (symbol == "SPY")
        return 1.;
    if (symbol == "SPX")
        return 10.;
    if (symbol == "QQQ")
        return 500. / 597.;
    if (symbol == "NDX")
        return 20000. / 597.;
    return 0.;
}
QVector<qint64> sample_times(const Query& q) {
    QDate day = q.session;
    if (!day.isValid() && is_intraday(q.interval) && !q.month.isEmpty()) {
        day = QDate::fromString(q.month + "-01", Qt::ISODate);
        day = day.addMonths(1).addDays(-1);
    }
    if (!day.isValid())
        day = today_eastern();
    while (day.dayOfWeek() > 5)
        day = day.addDays(-1);
    QVector<qint64> times;
    if (is_intraday(q.interval)) {
        const int minutes = q.interval.first(q.interval.size() - 3).toInt();
        const int count = std::min(78, (390 + minutes - 1) / minutes);
        const auto first = QDateTime(day, QTime(9, 30), eastern());
        for (int i = 0; i < count; ++i)
            times.append(first.addSecs(i * 60 * minutes).toMSecsSinceEpoch());
    } else {
        for (int i = 0; i < 78; ++i) {
            times.prepend(period_start(day, q.interval).startOfDay(QTimeZone::UTC).toMSecsSinceEpoch());
            if (q.interval == "monthly")
                day = day.addMonths(-1);
            else if (q.interval == "weekly")
                day = day.addDays(-7);
            else
                do {
                    day = day.addDays(-1);
                } while (day.dayOfWeek() > 5);
        }
    }
    return times;
}
Result demo(const Query& q, bool price) {
    const auto error = price ? validate_axis(q) : validate(q);
    if (!error.isEmpty())
        return fail(error);
    const auto scale = sample_scale(q);
    if (!scale)
        return fail(message("The fictional charts cover SPY, QQQ, SPX and NDX."));
    if (q.session.isValid() && q.session.dayOfWeek() > 5 && is_intraday(q.interval))
        return fail(message("Choose a weekday for the fictional intraday trading session."));
    const auto* spec = price ? nullptr : spec_for(q.function);
    if (!price && ((spec->uses_period && q.period != 14) || (spec->uses_series && q.series != "close")))
        return fail(message(
            "The fixed fictional study uses period 14 and close. Custom inputs are available with provider data."));
    const auto times = sample_times(q);
    const int start = 78 - static_cast<int>(times.size());
    if (!price && spec->function == "VWAP") {
        Series line{"VWAP", {}};
        double weighted = 0, volume = 0;
        for (int i = 0; i < times.size(); ++i) {
            const auto j = start + i;
            const double typical =
                (price_line("high").values[j] + price_line("low").values[j] + price_line("close").values[j]) / 3.;
            const auto v = price_line("volume").values[j];
            weighted += typical * v;
            volume += v;
            line.points.append(QPointF(times[i], weighted / volume * scale));
        }
        return {{line}, {}};
    }
    Result out;
    for (const auto& fixture : data) {
        if (price && (QLatin1String(fixture.function) != QLatin1String("_price") ||
                      QLatin1String(fixture.label) != QLatin1String("close")))
            continue;
        if (!price && QLatin1String(fixture.function) != spec->function)
            continue;
        Series line{price ? QStringLiteral("Close") : QString::fromLatin1(fixture.label), {}};
        const double factor = (price || spec->unit == "Price" || spec->unit == "Price change") ? scale : 1.;
        for (int i = 0; i < times.size(); ++i)
            line.points.append(QPointF(times[i], fixture.values[start + i] * factor));
        out.series.append(line);
    }
    return out;
}
} // namespace

const QVector<IndicatorSpec>& registry() {
    // The public UW technical-indicator endpoint exposes interval, time_period,
    // series_type and intraday month. Function-specific settings outside this schema are not sent.
    static const QVector<IndicatorSpec> specs{
        {"SMA", "Simple moving average", "Price", true, true, true},
        {"EMA", "Exponential moving average", "Price", true, true, true},
        {"WMA", "Weighted moving average", "Price", true, true, true},
        {"DEMA", "Double exponential moving average", "Price", true, true, true},
        {"TEMA", "Triple exponential moving average", "Price", true, true, true},
        {"TRIMA", "Triangular moving average", "Price", true, true, true},
        {"KAMA", "Kaufman adaptive moving average", "Price", true, true, true},
        {"MAMA", "MESA adaptive moving average", "Price", true, false, true},
        {"T3", "Triple exponential moving average (T3)", "Price", true, true, true},
        {"MACD", "Moving average convergence/divergence", "Price change", false, false, true},
        {"MACDEXT", "MACD with extended average types", "Price change", false, false, true},
        {"STOCH", "Slow stochastic", "Oscillator", false, false, false},
        {"STOCHF", "Fast stochastic", "Oscillator", false, false, false},
        {"RSI", "Relative strength index", "Index", false, true, true},
        {"STOCHRSI", "Stochastic relative strength index", "Oscillator", false, true, true},
        {"WILLR", "Williams %R", "Percent", false, true, false},
        {"ADX", "Average directional index", "Index", false, true, false},
        {"ADXR", "Average directional index rating", "Index", false, true, false},
        {"APO", "Absolute price oscillator", "Price change", false, false, true},
        {"PPO", "Percentage price oscillator", "Percent", false, false, true},
        {"MOM", "Momentum", "Price change", false, true, true},
        {"BOP", "Balance of power", "Oscillator", false, false, false},
        {"CCI", "Commodity channel index", "Index", false, true, false},
        {"CMO", "Chande momentum oscillator", "Oscillator", false, true, true},
        {"ROC", "Rate of change", "Percent", false, true, true},
        {"ROCR", "Rate of change ratio", "Ratio", false, true, true},
        {"AROON", "Aroon up and down", "Percent", false, true, false},
        {"AROONOSC", "Aroon oscillator", "Oscillator", false, true, false},
        {"MFI", "Money flow index", "Index", false, true, false},
        {"TRIX", "Triple-smoothed rate of change", "Percent", false, true, true},
        {"ULTOSC", "Ultimate oscillator", "Oscillator", false, false, false},
        {"DX", "Directional movement index", "Index", false, true, false},
        {"MINUS_DI", "Minus directional indicator", "Index", false, true, false},
        {"PLUS_DI", "Plus directional indicator", "Index", false, true, false},
        {"MINUS_DM", "Minus directional movement", "Price change", false, true, false},
        {"PLUS_DM", "Plus directional movement", "Price change", false, true, false},
        {"BBANDS", "Bollinger Bands", "Price", true, true, true},
        {"MIDPOINT", "Midpoint of price series", "Price", true, true, true},
        {"MIDPRICE", "Midpoint of high and low", "Price", true, true, false},
        {"SAR", "Parabolic SAR", "Price", true, false, false},
        {"TRANGE", "True range", "Price change", false, false, false},
        {"ATR", "Average true range", "Price change", false, true, false},
        {"NATR", "Normalized average true range", "Percent", false, true, false},
        {"AD", "Chaikin accumulation/distribution", "Volume", false, false, false},
        {"ADOSC", "Chaikin A/D oscillator", "Volume", false, false, false},
        {"OBV", "On-balance volume", "Volume", false, false, false},
        {"HT_TRENDLINE", "Hilbert transform trendline", "Price", true, false, true},
        {"HT_SINE", "Hilbert transform sine wave", "Oscillator", false, false, true},
        {"HT_TRENDMODE", "Hilbert transform trend mode", "Mode", false, false, true},
        {"HT_DCPERIOD", "Hilbert dominant cycle period", "Bars", false, false, true},
        {"HT_DCPHASE", "Hilbert dominant cycle phase", "Degrees", false, false, true},
        {"HT_PHASOR", "Hilbert transform phasor", "Price change", false, false, true},
        {"VWAP", "Volume-weighted average price", "Price", true, false, false}};
    return specs;
}
QStringList intervals() {
    return {"1min", "5min", "15min", "30min", "60min", "daily", "weekly", "monthly"};
}
bool is_intraday(const QString& interval) {
    return interval.endsWith(QLatin1String("min"));
}
QString validate(const Query& q) {
    const auto axis = validate_axis(q);
    if (!axis.isEmpty())
        return axis;
    const auto* spec = spec_for(q.function);
    if (!spec)
        return message("Choose a supported Unusual Whales indicator.");
    if (spec->uses_period && q.period < 1)
        return message("The indicator period must be positive.");
    if (spec->uses_series && !QStringList{"close", "open", "high", "low"}.contains(q.series))
        return message("Choose close, open, high or low as the input price.");
    if (spec->function == "VWAP" && !is_intraday(q.interval))
        return message("VWAP requires an intraday interval.");
    return {};
}
QUrl endpoint(const Query& q) {
    if (!validate(q).isEmpty() || outside_live_history(q))
        return {};
    const auto& spec = *spec_for(q.function);
    QUrl url("https://api.unusualwhales.com/api/stock/" + ticker(q) + "/technical-indicator/" + spec.function);
    QUrlQuery params;
    params.addQueryItem("interval", q.interval);
    if (spec.uses_period)
        params.addQueryItem("time_period", QString::number(q.period));
    if (spec.uses_series)
        params.addQueryItem("series_type", q.series);
    if (is_intraday(q.interval) && !month_for(q).isEmpty())
        params.addQueryItem("month", month_for(q));
    url.setQuery(params);
    return url;
}
Result parse(const Query& q, const QJsonObject& response) {
    if (const auto bad = validate(q); !bad.isEmpty())
        return fail(bad);
    const auto& spec = *spec_for(q.function);
    if (!response.value("data").isArray())
        return fail(message("The technical-indicator response has no data array."));
    const auto data = response.value("data").toArray();
    QMap<qint64, QMap<QString, double>> rows;
    QSet<QString> labels;
    for (const auto& entry : data) {
        const auto row = entry.toObject();
        if (!matches(row, "ticker", ticker(q)) || !matches(row, "interval", q.interval) ||
            !matches(row, "indicator", spec.function) ||
            (spec.uses_series && row.contains("series_type") && !row.value("series_type").isNull() &&
             !matches(row, "series_type", q.series)))
            return fail(message("The provider returned a different ticker, indicator, interval or input series."));
        if (spec.uses_period && row.contains("time_period") && !row.value("time_period").isNull() &&
            numeric(row.value("time_period")) != std::optional<double>{double(q.period)})
            return fail(message("The provider returned a different indicator period."));
        const auto t = stamp(row.value("date").toString(), q.interval, false);
        if (!t)
            return fail(message("Indicator rows do not contain a usable date or intraday timestamp at this interval."));
        if (!within(q, t->date))
            continue;
        if (!row.value("values").isObject())
            return fail(message("The provider did not supply the indicator output fields."));
        const auto values = row.value("values").toObject();
        auto& dest = rows[t->ms];
        for (auto it = values.begin(); it != values.end(); ++it) {
            const auto n = numeric(it.value());
            if (!n || it.key().isEmpty())
                continue;
            if (dest.contains(it.key()) && dest.value(it.key()) != *n)
                return fail(message("The response contains conflicting values for the same indicator timestamp."));
            dest.insert(it.key(), *n);
            labels.insert(it.key());
        }
    }
    QStringList sorted = labels.values();
    sorted.sort(Qt::CaseInsensitive);
    Result out;
    for (const auto& key : sorted) {
        Series line{key, {}};
        line.points.reserve(rows.size());
        for (auto it = rows.cbegin(); it != rows.cend(); ++it)
            line.points.append(QPointF(it.key(), it.value().value(key, missing)));
        out.series.append(std::move(line));
    }
    if (out.series.isEmpty())
        return fail(message("No numeric indicator observations were returned for this selection."));
    return out;
}
Result sample(const Query& q) {
    return demo(q, false);
}
QUrl price_endpoint(const Query& q) {
    if (!validate_axis(q).isEmpty() || outside_live_history(q))
        return {};
    QString size;
    if (is_intraday(q.interval))
        size = q.interval == "60min" ? "1h" : q.interval.first(q.interval.size() - 3) + "m";
    else
        size = q.interval == "weekly" ? "1w" : "1d";
    QUrl url("https://api.unusualwhales.com/api/stock/" + ticker(q) + "/ohlc/" + size);
    QUrlQuery params;
    params.addQueryItem("market_time[]", "r");
    params.addQueryItem("limit", "2500");
    const auto today = today_eastern();
    const auto earliest = today.addYears(-2);
    if (is_intraday(q.interval) && q.session.isValid()) {
        params.addQueryItem("date", q.session.toString(Qt::ISODate));
    } else {
        auto end = q.session.isValid() ? q.session : today;
        auto start = earliest;
        if (is_intraday(q.interval)) {
            const auto month = q.month.isEmpty() ? QDate(today.year(), today.month(), 1)
                                                 : QDate::fromString(q.month + "-01", Qt::ISODate);
            start = std::max(start, month);
            end = std::min(end, month.addMonths(1).addDays(-1));
        }
        if (start == end) {
            params.addQueryItem("date", end.toString(Qt::ISODate));
        } else {
            // OHLC accepts a relative timeframe and end_date, not a start_date.
            params.addQueryItem("timeframe", QString::number(start.daysTo(end)) + "D");
            params.addQueryItem("end_date", end.toString(Qt::ISODate));
        }
    }
    url.setQuery(params);
    return url;
}
Result parse_price(const Query& q, const QJsonObject& response) {
    if (const auto bad = validate_axis(q); !bad.isEmpty())
        return fail(bad);
    if (!response.value("data").isArray())
        return fail(message("The price response has no candle data array."));
    const auto data = response.value("data").toArray();
    QMap<qint64, QPair<QDate, double>> bars;
    for (const auto& entry : data) {
        const auto row = entry.toObject();
        if (!matches(row, "ticker", ticker(q)))
            return fail(message("The provider returned prices for a different ticker."));
        if (row.contains("market_time") && !row.value("market_time").isNull() &&
            row.value("market_time").toString() != "r")
            continue;
        const auto t = stamp(row.value(is_intraday(q.interval) ? "start_time" : "date").toString(), q.interval, true);
        if (!t)
            return fail(message("The provider returned a candle without a usable time."));
        if (!within(q, t->date))
            continue;
        auto close = numeric(row.value("close"));
        const double val = close && *close > 0 ? *close : missing;
        auto previous = bars.constFind(t->ms);
        if (previous != bars.cend()) {
            // For monthly, use the last returned trading day's close in each calendar month.
            if (previous.value().first > t->date)
                continue;
            if (previous.value().first == t->date) {
                if (std::isnan(val))
                    continue;
                if (std::isfinite(previous.value().second) && previous.value().second != val)
                    return fail(message("The provider returned conflicting closes for one candle."));
            }
        }
        bars.insert(t->ms, {t->date, val});
    }
    Series line{"Close", {}};
    bool has_price = false;
    for (auto it = bars.cbegin(); it != bars.cend(); ++it) {
        has_price |= std::isfinite(it.value().second);
        line.points.append(QPointF(it.key(), it.value().second));
    }
    if (!has_price)
        return fail(message("No reference closes were returned for this ticker and interval."));
    return {{std::move(line)}, {}};
}
Result sample_price(const Query& q) {
    return demo(q, true);
}
} // namespace fincept::uwindicators
