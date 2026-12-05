#include "screens/fno/ChainNodePanel.h"

#include "datahub/DataHub.h"
#include "datahub/DataHubMetaTypes.h"
#include "screens/fno/FnoChainState.h"
#include "screens/fno/FnoFormat.h"
#include "screens/fno/OptionChainModel.h"
#include "screens/fno/OptionChainTable.h"
#include "screens/fno/UnusualWhalesFutures.h"
#include "services/markets/MarketDataService.h"
#include "services/options/OptionChainTypes.h"
#include "services/quant_data/QuantDataClient.h"
#include "ui/theme/Theme.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QPainter>
#include <QPushButton>
#include <QSet>
#include <QSignalBlocker>
#include <QTimeZone>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <limits>

namespace fincept::screens::fno {
using services::HistoryPoint;
using services::options::OptionChain;
namespace {
const QTimeZone market_zone("America/New_York");
const QDate sample_session(2026, 12, 2);
const QString sample_source = QStringLiteral("example_us");
using Levels = QMap<qint64, double>;

QString price(double value) { return QLocale().toString(value, 'f', 2); }
QString level_price(double value) {
    // Preserve fractional option strikes, including the OCC thousandth, in chart labels and tooltips.
    const double thousandths = std::round(value * 1000.);
    return QLocale().toString(value, 'f', std::abs(thousandths - std::round(value * 100.) * 10.) > .5 ? 3 : 2);
}
QString signed_value(double value) {
    return (value > 0 ? QStringLiteral("+") : QString()) + price(value);
}

QDateTime local_time(qint64 epoch) { return QDateTime::fromSecsSinceEpoch(epoch, market_zone); }

Levels rank_levels(const quantdata::AnalyticsPage& page, const OptionChain& chain) {
    if (page.strikes.isEmpty() || chain.rows.isEmpty())
        return {};
    QSet<qint64> listed;
    for (const auto& row : chain.rows)
        listed.insert(OptionChainModel::strike_key(row.strike));
    QVector<quantdata::StrikeExposure> ranked;
    for (const auto& s : page.strikes) {
        if (s.gex && std::isfinite(*s.gex) && *s.gex != 0 && std::isfinite(s.strike) && s.strike > 0 &&
            listed.contains(OptionChainModel::strike_key(s.strike)))
            ranked.append(s);
    }
    std::sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) {
        const auto aa = std::abs(*a.gex), bb = std::abs(*b.gex);
        return aa == bb ? a.strike < b.strike : aa > bb;
    });
    Levels levels;
    for (const auto& s : ranked) {
        levels.insert(OptionChainModel::strike_key(s.strike), *s.gex);
        if (levels.size() == 5)
            break;
    }
    return levels;
}

QVector<HistoryPoint> valid_bars(const QVector<HistoryPoint>& input, const QDate& session) {
    // This is an intraday chart. A stale cached history for a different session cannot be joined.
    QMap<qint64, HistoryPoint> bars;
    for (const auto& bar : input) {
        if (local_time(bar.timestamp).date() != session || !std::isfinite(bar.open) ||
            !std::isfinite(bar.close) || !std::isfinite(bar.low) || !std::isfinite(bar.high) ||
            bar.low <= 0 || bar.low > std::min(bar.open, bar.close) || bar.high < std::max(bar.open, bar.close))
            continue;
        bars.insert(bar.timestamp, bar);
    }
    return bars.values();
}

struct PairedClose { qint64 time; double cash, future; };

std::optional<PairedClose> paired_close(const QVector<HistoryPoint>& index, const QVector<HistoryPoint>& futures,
                                        qint64 cutoff) {
    auto i = index.crbegin(), j = futures.crbegin();
    while (i != index.crend() && j != futures.crend()) {
        if (i->timestamp == j->timestamp) {
            // Yahoo timestamps mark the start of the bar. For a timed exposure snapshot, use only
            // bars that had closed by that instant, including the paired example at 14:30 ET.
            if (i->timestamp + 300 > cutoff) {
                ++i;
                ++j;
                continue;
            }
            return PairedClose{i->timestamp, i->close, j->close};
        }
        if (i->timestamp > j->timestamp)
            ++i;
        else
            ++j;
    }
    return {};
}
} // namespace

class StrikePriceChart final : public QWidget {
  public:
    explicit StrikePriceChart(QWidget* parent) : QWidget(parent) {
        setObjectName(QStringLiteral("fnoNodeCandles"));
        setAccessibleName(tr("Underlying price candles and option strike levels"));
        setMinimumHeight(163);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }

    void set_series(const QVector<HistoryPoint>& bars, const Levels& levels, double basis, bool projected) {
        bars_ = bars;
        levels_ = levels;
        basis_ = basis;
        projected_ = projected;
        QStringList summary;
        for (auto i = levels.cbegin(); i != levels.cend(); ++i) {
            const double strike = i.key() / 1000.0;
            summary << tr("Strike %1, chart level %2, net GEX %3 USD per 1% move")
                           .arg(level_price(strike), level_price(strike + basis), signed_value(i.value()));
        }
        setAccessibleDescription(tr("%1 five-minute candles. %2").arg(bars.size()).arg(summary.join(QStringLiteral(". "))));
        setToolTip(summary.join(QLatin1Char('\n')));
        update();
    }

  protected:
    void paintEvent(QPaintEvent*) override {
        using namespace ui;
        QPainter p(this);
        p.fillRect(rect(), QColor(colors::BG_SURFACE()));
        p.setFont(fonts::font());
        const QFontMetrics fm(p.font());
        if (bars_.isEmpty()) {
            p.setPen(QColor(colors::TEXT_SECONDARY()));
            p.drawText(rect(), Qt::AlignCenter, tr("No five-minute prices for this session"));
            return;
        }
        const int axis = fm.horizontalAdvance(price(bars_.last().close)) + 15;
        const int legend = levels_.isEmpty() ? 12 : fm.horizontalAdvance(projected_ ? QStringLiteral("K 12,345.00 → 12,345.00")
                                                                                   : QStringLiteral("K 12,345.00")) + 14;
        const QRectF plot(axis, 12, width() - axis - legend, height() - fm.height() - 28);
        if (plot.width() < 30 || plot.height() < 25)
            return;
        double low = std::numeric_limits<double>::max(), high = 0;
        for (const auto& b : bars_) {
            low = std::min(low, b.low);
            high = std::max(high, b.high);
        }
        for (auto i = levels_.cbegin(); i != levels_.cend(); ++i) {
            const double level = i.key() / 1000.0 + basis_;
            low = std::min(low, level);
            high = std::max(high, level);
        }
        const double pad = std::max((high - low) * .08, std::max(.01, high * .00003));
        high += pad;
        low -= pad;
        const auto y = [&](double v) { return plot.bottom() - (v - low) * plot.height() / (high - low); };
        for (int i = 0; i <= 4; ++i) {
            const double v = low + (high - low) * i / 4.0;
            p.setPen(QColor(colors::BORDER_DIM()));
            p.drawLine(QPointF(plot.left(), y(v)), QPointF(plot.right(), y(v)));
            p.setPen(QColor(colors::TEXT_SECONDARY()));
            p.drawText(QRectF(0, y(v) - fm.height() / 2., axis - 6, fm.height()), Qt::AlignRight | Qt::AlignVCenter, price(v));
        }
        const qint64 first = bars_.first().timestamp, last = bars_.last().timestamp;
        const auto x = [&](qint64 t) { return plot.left() + (double(t - first) + 150) * plot.width() / (last - first + 300); };
        const double w = std::clamp(190 * plot.width() / (last - first + 300), 1., 10.);
        for (const auto& b : bars_) {
            const auto c = QColor(b.close >= b.open ? colors::POSITIVE() : colors::NEGATIVE());
            p.setPen(c);
            p.drawLine(QPointF(x(b.timestamp), y(b.high)), QPointF(x(b.timestamp), y(b.low)));
            p.fillRect(QRectF(x(b.timestamp) - w / 2, y(std::max(b.open, b.close)), w,
                              std::max(1., std::abs(y(b.open) - y(b.close)))), c);
        }
        // Pack labels separately from their true strike coordinates so tightly clustered nodes remain legible.
        double next_label = plot.top();
        int remaining = levels_.size();
        for (auto i = levels_.cend(); i != levels_.cbegin(); --remaining) {
            --i;
            const double strike = i.key() / 1000.0, target = strike + basis_;
            const QColor c(i.value() > 0 ? colors::POSITIVE() : colors::NEGATIVE());
            p.setPen(QPen(c, 1, Qt::DashLine));
            p.drawLine(QPointF(plot.left(), y(target)), QPointF(plot.right(), y(target)));
            p.setPen(c);
            const double label = std::clamp(y(target) - fm.height() / 2., next_label,
                                            std::max(next_label, plot.bottom() - remaining * fm.height()));
            p.drawLine(QPointF(plot.right(), y(target)), QPointF(plot.right() + 5, label + fm.height() / 2.));
            const QString name = projected_ ? tr("K %1 → %2").arg(level_price(strike), level_price(target))
                                            : tr("K %1").arg(level_price(strike));
            p.drawText(QRectF(plot.right() + 7, label, legend - 7, fm.height()), Qt::AlignVCenter, name);
            next_label = label + fm.height();
        }
        p.setPen(QColor(colors::TEXT_SECONDARY()));
        const auto first_label = local_time(first).toString(QStringLiteral("HH:mm 'ET'"));
        const auto last_label = local_time(last).toString(QStringLiteral("HH:mm 'ET'"));
        const QRectF times(plot.left(), plot.bottom() + 4, plot.width(), fm.height());
        p.drawText(times, Qt::AlignLeft | Qt::AlignVCenter, first_label);
        p.drawText(times, Qt::AlignRight | Qt::AlignVCenter, last_label);
    }

  private:
    QVector<HistoryPoint> bars_;
    Levels levels_;
    double basis_ = 0;
    bool projected_ = false;
};

ChainNodePanel::ChainNodePanel(OptionChainTable* table, bool sample, QWidget* parent)
    : QWidget(parent), table_(table), sample_(sample) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 2, 6, 2);
    layout->setSpacing(3);
    if (!sample_) {
        auto* strip = new QHBoxLayout;
        expand_ = new QPushButton(tr("Price chart & GEX levels"), this);
        expand_->setObjectName(QStringLiteral("fnoNodeExpand"));
        expand_->setCheckable(true);
        strip->addWidget(expand_);
        auto* demo = new QPushButton(tr("Sample chart & chain"), this);
        demo->setObjectName(QStringLiteral("fnoNodeExample"));
        strip->addWidget(demo);
        strip->addStretch();
        layout->addLayout(strip);
        connect(demo, &QPushButton::clicked, this, [this] { show_example(this); });
    }
    body_ = new QWidget(this);
    auto* body = new QVBoxLayout(body_);
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(3);
    auto* controls = new QHBoxLayout;
    market_ = new QComboBox(body_);
    market_->setObjectName(QStringLiteral("fnoNodePriceMarket"));
    market_->setAccessibleName(tr("Chart instrument"));
    controls->addWidget(market_);
    levels_ = new QCheckBox(tr("GEX levels"), body_);
    levels_->setObjectName(QStringLiteral("fnoNodeLevels"));
    levels_->setToolTip(tr("Show the five listed strikes with the largest absolute net gamma exposure from open interest for the selected expiration."));
    levels_->setChecked(true);
    controls->addWidget(levels_);
    if (!sample_) {
        fetch_ = new QPushButton(tr("Load Unusual Whales GEX"), body_);
        fetch_->setObjectName(QStringLiteral("fnoNodeFetch"));
        fetch_->setProperty("fincept_agent_risk", QStringLiteral("spend"));
        fetch_->setToolTip(tr("Use the Unusual Whales key saved in Options Flow to load open-interest gamma exposure for this session and expiration."));
        controls->addWidget(fetch_);
        client_ = new services::QuantDataClient(this);
        connect(fetch_, &QPushButton::clicked, this, &ChainNodePanel::fetch_levels);
        connect(client_, &services::QuantDataClient::analytics_received, this, [this](const quantdata::AnalyticsPage& page) {
            if (page.ticker != query_.ticker || page.expiration != query_.expiration || page.session_date != query_.session_date)
                return;
            exposure_ = page;
            exposure_message_ = page.error;
            fetch_->setEnabled(true);
            refresh();
        });
        connect(client_, &services::QuantDataClient::request_failed, this, [this](const QString& reason) {
            exposure_ = {};
            exposure_message_ = reason;
            fetch_->setEnabled(!query_.ticker.isEmpty());
            refresh();
        });
    }
    controls->addStretch();
    body->addLayout(controls);

    if (!sample_) {
        contract_controls_ = new QWidget(body_);
        auto* contract_row = new QHBoxLayout(contract_controls_);
        contract_row->setContentsMargins(0, 0, 0, 0);
        discover_ = new QPushButton(tr("Find CME contracts"), contract_controls_);
        discover_->setObjectName(QStringLiteral("fnoUwContractsFetch"));
        discover_->setProperty("fincept_agent_risk", QStringLiteral("spend"));
        discover_->setToolTip(tr("Request outright CME contracts active over the last three CME sessions."));
        contract_row->addWidget(discover_);
        contracts_ = new QComboBox(contract_controls_);
        contracts_->setObjectName(QStringLiteral("fnoUwContract"));
        contracts_->setAccessibleName(tr("Dated CME futures contract"));
        contracts_->setPlaceholderText(tr("Select a contract"));
        contract_row->addWidget(contracts_);
        load_candles_ = new QPushButton(tr("Load 5m candles"), contract_controls_);
        load_candles_->setObjectName(QStringLiteral("fnoUwCandlesFetch"));
        load_candles_->setProperty("fincept_agent_risk", QStringLiteral("spend"));
        load_candles_->setToolTip(tr("Request five days of five-minute candles for this dated contract and show the selected equity session."));
        contract_row->addWidget(load_candles_);
        contract_row->addStretch();
        body->addWidget(contract_controls_);
        futures_client_ = new services::QuantDataClient(this);
        connect(discover_, &QPushButton::clicked, this, [this] { request_contracts(true); });
        connect(load_candles_, &QPushButton::clicked, this, [this] { request_contracts(false); });
        connect(contracts_, &QComboBox::currentIndexChanged, this, [this] {
            reset_contract_request();
            future_bars_.clear();
            refresh();
        });
        connect(futures_client_, &services::QuantDataClient::research_received, this, &ChainNodePanel::accept_futures);
        connect(futures_client_, &services::QuantDataClient::request_failed, this, [this](const QString& reason) {
            futures_request_ = FuturesRequest::None;
            future_bars_.clear();
            futures_message_ = reason;
            refresh();
        });
    }

    info_ = new QLabel(body_);
    info_->setObjectName(QStringLiteral("fnoNodeChartContext"));
    info_->setTextFormat(Qt::PlainText);
    info_->setWordWrap(true);
    body->addWidget(info_);
    chart_ = new StrikePriceChart(body_);
    chart_->setMaximumHeight(sample_ ? 320 : 215);
    body->addWidget(chart_, 1);
    exposure_info_ = new QLabel(body_);
    exposure_info_->setObjectName(QStringLiteral("fnoNodeExposureContext"));
    exposure_info_->setToolTip(tr("Unusual Whales estimates dealer exposure from open interest. Individual strikes may have different calculation times. Its SPX, NDX, RUT and VIX index books include their corresponding weekly roots."));
    exposure_info_->setTextFormat(Qt::PlainText);
    exposure_info_->setWordWrap(true);
    body->addWidget(exposure_info_);
    layout->addWidget(body_);
    if (expand_) {
        body_->hide();
        connect(expand_, &QPushButton::toggled, this, [this](bool open) {
            body_->setVisible(open);
            if (open)
                bind_history();
            else {
                stop_history();
                reset_contract_request();
                client_->cancel();
                fetch_->setEnabled(!query_.ticker.isEmpty() && query_.session_date.isValid() && query_.expiration.isValid());
                if (exposure_message_ == tr("Loading Unusual Whales GEX…"))
                    exposure_message_.clear();
            }
            refresh();
        });
    }
    connect(levels_, &QCheckBox::toggled, this, [this] { refresh(); });
    connect(market_, &QComboBox::currentIndexChanged, this, [this] {
        if (!sample_) {
            reset_contract_request();
            future_bars_.clear();
            bind_history();
        }
        refresh();
    });
    refresh();
}

void ChainNodePanel::clear_context() { set_chain_context({}); }

void ChainNodePanel::set_chain_context(const OptionChain& chain, bool retrieval_date) {
    const bool usable = !chain.rows.isEmpty() && (fno_is_us_source(chain.broker_id) || chain.broker_id == sample_source);
    quantdata::AnalyticsQuery next;
    if (usable) {
        next.ticker = fno_us_chain_symbol(chain.underlying);
        next.expiration = QDate::fromString(chain.expiry, Qt::ISODate);
        // Some broker expiry strings use dd-MMM-yy. Parse them with the exchange's English month names.
        if (!next.expiration.isValid())
            next.expiration = QLocale::c().toDate(chain.expiry, QStringLiteral("dd-MMM-yy"), 2000);
        if (!retrieval_date && chain.timestamp_ms > 0)
            next.session_date = QDateTime::fromMSecsSinceEpoch(chain.timestamp_ms, market_zone).date();
    }
    chain_time_ = usable && !retrieval_date && chain.timestamp_ms > 0
                      ? QDateTime::fromMSecsSinceEpoch(chain.timestamp_ms, market_zone) : QDateTime{};
    if (next.ticker == query_.ticker && next.expiration == query_.expiration && next.session_date == query_.session_date &&
        source_ == chain.broker_id && retrieval_date_ == retrieval_date) {
        refresh(); // The quote time or listed strikes may have changed on a same-contract refresh.
        return;
    }
    stop_history();
    if (client_)
        client_->cancel();
    reset_contract_request();
    if (contracts_) {
        const QSignalBlocker block(contracts_);
        contracts_->clear();
    }
    query_ = next;
    source_ = chain.broker_id;
    retrieval_date_ = retrieval_date;
    cash_bars_.clear();
    future_bars_.clear();
    exposure_ = {};
    price_error_.clear();
    exposure_message_.clear();
    future_ = query_.ticker == QLatin1String("SPX") ? QStringLiteral("ES=F") :
              query_.ticker == QLatin1String("NDX") ? QStringLiteral("NQ=F") : QString();
    {
        QSignalBlocker block(market_);
        market_->clear();
        market_->addItem(next.ticker.isEmpty() ? tr("Underlying price") : tr("%1 price").arg(next.ticker));
        if (!future_.isEmpty()) {
            const QString product = future_.section(QLatin1Char('='), 0, 0);
            if (sample_) {
                market_->addItem(tr("%1Z6 dated futures · fictional").arg(product));
                market_->setCurrentIndex(1);
            } else {
                market_->addItem(tr("%1 continuous futures · Yahoo Finance").arg(product));
                market_->addItem(tr("%1 dated contracts · Unusual Whales").arg(product));
            }
        }
    }
    if (fetch_)
        fetch_->setEnabled(!next.ticker.isEmpty() && next.expiration.isValid() && next.session_date.isValid());
    if (!sample_ && isVisible() && expand_->isChecked())
        bind_history();
    refresh();
}

void ChainNodePanel::stop_history() {
    auto& hub = datahub::DataHub::instance();
    for (const QString& topic : std::as_const(topics_)) {
        hub.unsubscribe(this, topic);
        hub.unsubscribe_errors(this, topic);
    }
    topics_.clear();
}

void ChainNodePanel::bind_history() {
    stop_history();
    if (sample_ || query_.ticker.isEmpty() || !query_.session_date.isValid() || !expand_->isChecked() || !isVisible())
        return;
    // Some option roots have scaled strike units. In particular, ^DJI is not the price scale of
    // DJX options. Only join an index root to a verified same-scale public price series.
    static const QMap<QString, QString> index_prices{{QStringLiteral("SPX"), QStringLiteral("^GSPC")},
                                                     {QStringLiteral("NDX"), QStringLiteral("^NDX")},
                                                     {QStringLiteral("RUT"), QStringLiteral("^RUT")},
                                                     {QStringLiteral("VIX"), QStringLiteral("^VIX")},
                                                     {QStringLiteral("OEX"), QStringLiteral("^OEX")}};
    const QString cash = fno_is_us_index_root(query_.ticker) ? index_prices.value(query_.ticker) : query_.ticker;
    if (cash.isEmpty()) {
        price_error_ = tr("No verified same-scale price series for %1. Exposure remains available in chain strike units.")
                           .arg(query_.ticker);
        refresh();
        return;
    }
    QStringList symbols{cash};
    if (market_->currentIndex() == 1 && !future_.isEmpty())
        symbols << future_;
    price_error_.clear();
    auto& hub = datahub::DataHub::instance();
    for (const auto& symbol : symbols) {
        const QString topic = services::MarketDataService::history_topic(symbol, QStringLiteral("5d"), QStringLiteral("5m"));
        topics_.append(topic);
        const bool is_future = symbol == future_;
        const QDate session = query_.session_date;
        hub.subscribe(this, topic, [this, session, topic, is_future](const QVariant& data) {
            if (!topics_.contains(topic) || session != query_.session_date)
                return;
            (is_future ? future_bars_ : cash_bars_) = valid_bars(data.value<QVector<HistoryPoint>>(), session);
            refresh();
        });
        hub.subscribe_errors(this, topic, [this, session, topic, symbol](const QString& reason) {
            if (topics_.contains(topic) && query_.session_date == session) {
                price_error_ = symbol + QStringLiteral(" · ") + reason;
                refresh();
            }
        });
    }
}

bool ChainNodePanel::dated_futures() const {
    return !sample_ && !future_.isEmpty() && market_->currentIndex() == 2;
}

void ChainNodePanel::reset_contract_request() {
    if (futures_client_)
        futures_client_->cancel();
    futures_request_ = FuturesRequest::None;
    futures_message_.clear();
}

void ChainNodePanel::request_contracts(bool list) {
    if (!dated_futures() || !isVisible() || !expand_->isChecked() || !query_.session_date.isValid())
        return;
    reset_contract_request();
    future_bars_.clear();
    if (list) {
        const QSignalBlocker block(contracts_);
        contracts_->clear();
    }
    const QString product = future_.section(QLatin1Char('='), 0, 0);
    const QUrl url = list ? uwfutures::contracts_url(product) : uwfutures::candles_url(product, contracts_->currentData().toString());
    if (url.isEmpty())
        return;
    const auto key = futures_client_->has_api_key();
    if (!key.is_ok() || !key.value()) {
        futures_message_ = key.is_err() ? tr("Could not read the Unusual Whales key from secure storage.")
                                        : tr("Save an Unusual Whales key in Options Flow to request CME data.");
        refresh();
        return;
    }
    futures_request_ = list ? FuturesRequest::Contracts : FuturesRequest::Candles;
    futures_message_ = list ? tr("Requesting active CME contracts…") : tr("Requesting five-minute CME candles…");
    refresh();
    futures_client_->fetch_research(url);
}

void ChainNodePanel::accept_futures(const QJsonObject& reply) {
    const auto request = futures_request_;
    futures_request_ = FuturesRequest::None;
    if (request == FuturesRequest::None || !dated_futures())
        return;
    const QString product = future_.section(QLatin1Char('='), 0, 0);
    futures_message_.clear();
    if (request == FuturesRequest::Contracts) {
        const QDate today = QDateTime::currentDateTimeUtc().toTimeZone(market_zone).date();
        const auto rows = uwfutures::parse_contracts(reply, product, std::max(today, query_.session_date));
        const QSignalBlocker block(contracts_);
        contracts_->clear();
        if (rows.is_err())
            futures_message_ = QString::fromStdString(rows.error());
        else {
            for (const auto& row : rows.value())
                contracts_->addItem(tr("%1 · expires %2").arg(row.symbol, row.expiry.toString(Qt::ISODate)), row.symbol);
            if (rows.value().isEmpty())
                futures_message_ = tr("No dated outright %1 contracts matched the active CME list.").arg(product);
        }
    } else {
        auto bars = uwfutures::parse_candles(reply, query_.session_date);
        if (bars.is_err())
            futures_message_ = QString::fromStdString(bars.error());
        else {
            future_bars_ = std::move(bars.value());
            if (future_bars_.isEmpty())
                futures_message_ = tr("No contract candles matched this equity session in the last five days of data.");
        }
    }
    refresh();
}

void ChainNodePanel::fetch_levels() {
    if (sample_ || query_.ticker.isEmpty() || !query_.expiration.isValid() || !query_.session_date.isValid())
        return;
    const auto key = client_->has_api_key();
    if (!key.is_ok() || !key.value()) {
        exposure_ = {};
        exposure_message_ = key.is_err() ? tr("Could not read the Unusual Whales key from secure storage.")
                                         : tr("Save an Unusual Whales API key in Options Flow to load the selected expiration.");
        refresh();
        return;
    }
    exposure_ = {};
    exposure_message_ = tr("Loading Unusual Whales GEX…");
    fetch_->setEnabled(false);
    refresh();
    client_->fetch_analytics(quantdata::AnalyticsKind::Nodes, query_);
}

void ChainNodePanel::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (!sample_)
        bind_history();
}

void ChainNodePanel::hideEvent(QHideEvent* event) {
    stop_history();
    reset_contract_request();
    if (client_) {
        client_->cancel();
        fetch_->setEnabled(!query_.ticker.isEmpty() && query_.expiration.isValid() && query_.session_date.isValid());
        if (exposure_message_ == tr("Loading Unusual Whales GEX…"))
            exposure_message_.clear();
    }
    QWidget::hideEvent(event);
}

void ChainNodePanel::refresh() {
    const bool open = sample_ || expand_->isChecked();
    const bool projected = !future_.isEmpty() && market_->currentIndex() >= 1;
    const bool dated = dated_futures();
    if (contract_controls_) {
        contract_controls_->setVisible(dated);
        const bool can_load = dated && query_.session_date.isValid() && futures_request_ == FuturesRequest::None;
        discover_->setEnabled(can_load);
        load_candles_->setEnabled(can_load && contracts_->currentIndex() >= 0);
    }
    qint64 cutoff = QDateTime::currentSecsSinceEpoch();
    if (exposure_.as_of.isValid())
        cutoff = sample_ ? exposure_.as_of.toSecsSinceEpoch() : std::min(cutoff, exposure_.as_of.toSecsSinceEpoch());
    auto pair = projected ? paired_close(cash_bars_, future_bars_, cutoff) : std::nullopt;
    // A unit error (raw exchange integer price, wrong multiplier) must never yield a projected strike.
    const bool incompatible = pair && (pair->future > pair->cash * 2. || pair->future < pair->cash * .5);
    if (incompatible)
        pair.reset();
    const double basis = pair ? pair->future - pair->cash : 0.;
    const Levels ranked = rank_levels(exposure_, table_->chain_model()->chain());
    const bool show = open && levels_->isChecked() && !ranked.isEmpty();
    table_->chain_model()->set_exposure_levels(show ? ranked : Levels{});
    table_->setColumnHidden(OptionChainModel::ColGex, !show);
    if (!open)
        return;

    const auto& bars = projected ? future_bars_ : cash_bars_;
    const auto ts = [](qint64 t) { return local_time(t).toString(QStringLiteral("HH:mm 'ET'")); };
    QStringList context;
    if (!query_.ticker.isEmpty() && query_.session_date.isValid()) {
        context << tr("%1 · Query session %2 · Expiry %3").arg(query_.ticker, query_.session_date.toString(Qt::ISODate),
                                                 query_.expiration.toString(Qt::ISODate));
        if (chain_time_.isValid())
            context << tr("Chain quote %1").arg(chain_time_.toString(QStringLiteral("HH:mm 'ET'")));
        if (sample_)
            context << tr("Illustrative five-minute candles");
        else if (dated)
            context << tr("Unusual Whales CME 5m contract prices in index points · Advanced tier or futures add-on required · check last bar for freshness; cash reference from Yahoo Finance");
        else
            context << tr("Yahoo Finance five-minute candles · may be delayed");
        if (!bars.isEmpty())
            context << tr("Last bar %1").arg(ts(bars.last().timestamp));
        if (projected && pair) {
            const auto label = dated ? contracts_->currentData().toString()
                               : sample_ ? future_.section(QLatin1Char('='), 0, 0) + QStringLiteral("Z6") : future_;
            context << tr("Approximate basis %1 = %2 %3 − %4 %5 · latest paired closed bars starting %6")
                           .arg(signed_value(basis), label, price(pair->future), query_.ticker, price(pair->cash),
                                ts(pair->time));
        } else if (incompatible) {
            context << tr("The cash and futures prices are on incompatible scales. Projection unavailable.");
        } else if (projected) {
            context << tr("Projection requires closed cash and futures bars for the same five-minute interval.");
        }
    } else if (retrieval_date_) {
        context << tr("%1 · Expiry %2 · This chain reports its retrieval time only. Its trading session is unknown, so price and exposure cannot be matched.")
                       .arg(query_.ticker, query_.expiration.toString(Qt::ISODate));
    } else {
        context << tr("Select a US option chain to view its price chart and expiration-specific exposure.");
    }
    if (!price_error_.isEmpty())
        context << price_error_;
    if (dated && !futures_message_.isEmpty())
        context << futures_message_;
    info_->setText(context.join(QStringLiteral("   ·   ")));

    chart_->set_series(bars, show && (!projected || pair.has_value()) ? ranked : Levels{}, basis, projected);

    if (!exposure_message_.isEmpty()) {
        exposure_info_->setText(exposure_message_);
    } else if (!exposure_.ticker.isEmpty()) {
        const auto at = exposure_.as_of;
        const QString stamp = at.isValid() ? at.toTimeZone(market_zone).toString(QStringLiteral("yyyy-MM-dd HH:mm 'ET'"))
                                           : tr("exact time unavailable");
        const QString source = sample_ ? tr("Fictional sample") : tr("Unusual Whales");
        exposure_info_->setText(
            ranked.isEmpty()
                ? tr("%1 · Latest strike calculation %2 · No nonzero exposure matched this chain’s strikes.").arg(source, stamp)
                : tr("%1 · Latest strike calculation %2 · Top %3 listed strikes by absolute net open-interest GEX, USD per 1% move. Levels use one set of strike calculations across the chart.")
                      .arg(source, stamp).arg(ranked.size()));
    } else if (!query_.session_date.isValid()) {
        exposure_info_->clear();
    } else {
        exposure_info_->setText(tr("Load one exposure snapshot for the chain’s ticker, session and expiration."));
    }
}

void ChainNodePanel::set_sample(const QString& symbol) {
    const QDate expiry = sample_session.addDays(5 - sample_session.dayOfWeek());
    const quantdata::AnalyticsQuery q{symbol, sample_session, expiry};
    const auto page = quantdata::sample_analytics(quantdata::AnalyticsKind::Nodes, q);
    OptionChain fixture;
    fixture.underlying = symbol;
    fixture.expiry = expiry.toString(Qt::ISODate);
    fixture.broker_id = sample_source;
    fixture.timestamp_ms = page.as_of.toMSecsSinceEpoch();
    fixture.spot = page.spot.value_or(0.);
    for (const auto& s : page.strikes) {
        services::options::OptionChainRow row;
        row.strike = s.strike;
        // Zero tokens are intentional: the table rejects every trade and builder route for this example.
        fixture.rows.append(row);
    }
    std::sort(fixture.rows.begin(), fixture.rows.end(), [](const auto& a, const auto& b) { return a.strike < b.strike; });
    if (!fixture.rows.isEmpty()) {
        auto closest = std::min_element(fixture.rows.begin(), fixture.rows.end(), [&](const auto& a, const auto& b) {
            return std::abs(a.strike - fixture.spot) < std::abs(b.strike - fixture.spot);
        });
        closest->is_atm = true;
        for (auto& r : fixture.rows) {
            const double dist = std::abs(r.strike - fixture.spot);
            const double time_value = std::max(0.1, fixture.spot * .002 - dist * .04);
            r.ce_quote.ltp = std::max(0., fixture.spot - r.strike) + time_value;
            r.pe_quote.ltp = std::max(0., r.strike - fixture.spot) + time_value;
        }
    }
    table_->chain_model()->set_chain(fixture);
    set_chain_context(fixture);
    exposure_ = page;
    exposure_message_ = page.error;
    cash_bars_.clear();
    future_bars_.clear();
    // Paired synthetic SPX/ES observations for this example only. Never translate an ETF as a future.
    constexpr int n = 36;
    const qint64 cutoff = QDateTime(sample_session, QTime(14, 30), market_zone).toSecsSinceEpoch();
    const auto curve = [](int i) { return .0008 * std::sin(i * .43) + .0004 * std::cos(i * .92) + .000045 * i; };
    for (int i = 1; i <= n && fixture.spot > 0; ++i) {
        HistoryPoint b;
        b.timestamp = cutoff - (n - i + 1) * 300;
        b.open = fixture.spot * (1 + curve(i - 1) - curve(n));
        b.close = fixture.spot * (1 + curve(i) - curve(n));
        b.high = std::max(b.open, b.close) + fixture.spot * .00015;
        b.low = std::min(b.open, b.close) - fixture.spot * .00012;
        cash_bars_.append(b);
        if (!future_.isEmpty()) {
            const double offset = (symbol == QLatin1String("NDX") ? 32.75 : 8.25) + .2 * std::sin((i - n) * .33);
            b.open += offset;
            b.high += offset;
            b.low += offset;
            b.close += offset;
            future_bars_.append(b);
        }
    }
    refresh();
}

void ChainNodePanel::show_example(QWidget* parent) {
    auto* dialog = new QDialog(parent);
    dialog->setObjectName(QStringLiteral("fnoNodeExampleDialog"));
    dialog->setWindowTitle(tr("F&O · Sample chart and option chain"));
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    auto* outer = new QVBoxLayout(dialog);
    auto* top = new QHBoxLayout;
    auto* title = new QLabel(tr("Sample data · Read-only option chain"), dialog);
    title->setFont(ui::fonts::font(1, QFont::DemiBold));
    top->addWidget(title);
    top->addStretch();
    top->addWidget(new QLabel(tr("Underlying"), dialog));
    auto* symbols = new QComboBox(dialog);
    symbols->setObjectName(QStringLiteral("fnoNodeExampleSymbol"));
    symbols->setAccessibleName(tr("Example underlying"));
    symbols->addItems({QStringLiteral("SPX"), QStringLiteral("SPY"), QStringLiteral("NDX"), QStringLiteral("QQQ")});
    top->addWidget(symbols);
    outer->addLayout(top);
    auto* table = new OptionChainTable(dialog);
    table->setObjectName(QStringLiteral("fnoNodeExampleChain"));
    table->set_orders_enabled(false, tr("Illustrative contracts cannot be traded."));
    auto* panel = new ChainNodePanel(table, true, dialog);
    outer->addWidget(panel, 2);
    outer->addWidget(table, 1);
    connect(symbols, &QComboBox::currentTextChanged, panel, [panel](const QString& s) { panel->set_sample(s); });
    panel->set_sample(symbols->currentText());
    dialog->resize(960, 610);
    dialog->open();
}

} // namespace fincept::screens::fno
