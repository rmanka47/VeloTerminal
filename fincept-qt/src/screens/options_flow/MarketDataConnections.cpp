#include "screens/options_flow/MarketDataConnections.h"

#include "core/events/EventBus.h"
#include "core/market/MarketSessions.h"
#include "services/quant_data/QuantDataClient.h"
#include "services/unusual_whales/UnusualWhalesExplorerData.h"
#include "storage/secure/SecureStorage.h"

#include <QComboBox>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

namespace fincept::screens {
namespace {
using marketdesk::Feature;
QString utc(const QDateTime& t) {
    return t.isValid() ? t.toUTC().toString(Qt::ISODate) : QStringLiteral("unreported");
}
QString session(const QDateTime& time) {
    using namespace core::market;
    const auto* us = venue_by_code("NYSE");
    if (!time.isValid() || !us)
        return QStringLiteral("unreported");
    const auto status = session_status(*us, time);
    return status.venue_local_now.toString("yyyy-MM-dd") + " " + session_state_key(status.state) + " ET";
}
QTableWidgetItem* cell(const QString& value) {
    auto* item = new QTableWidgetItem(value);
    item->setToolTip(value);
    return item;
}
struct Column {
    QString key, label;
};
QList<Column> columns(Feature f) {
    if (f == Feature::Flow)
        return {{"created_at", "Alert UTC"},  {"ticker", "Ticker"},           {"alert_rule", "Alert rule"},
                {"option_chain", "Contract"}, {"total_premium", "Premium $"}, {"total_size", "Contracts"}};
    if (f == Feature::Gamma)
        return {{"time", "Calculation UTC"},
                {"strike", "Strike $"},
                {"call_gamma_oi", "Call GEX ($/1%)"},
                {"put_gamma_oi", "Put GEX ($/1%)"}};
    return {{"option_symbol", "OCC contract"},
            {"expiry", "Expiry"},
            {"right", "Type"},
            {"strike", "Strike $"},
            {"nbbo_bid", "Bid $"},
            {"nbbo_ask", "Ask $"},
            {"spread", "Spread $"},
            {"implied_volatility", "Trade IV %"},
            {"volume", "Volume"},
            {"open_interest", "OI"},
            {"delta", "Delta"},
            {"gamma", "Gamma"},
            {"theta", "Theta"},
            {"vega", "Vega"},
            {"rho", "Rho"},
            {"quote_status", "Quote status"},
            {"quote_timestamp", "Quote UTC"},
            {"last_price", "Last trade $"},
            {"last_tape_time", "Last trade UTC"},
            {"greek_timestamp", "Greeks UTC"}};
}
QString value(const QJsonObject& row, const QString& key) {
    if (key == "created_at" || key == "time" || key == "quote_timestamp" || key == "last_tape_time" ||
        key == "greek_timestamp")
        return utc(marketdesk::instant(row.value(key)));
    const auto code = row.value("option_symbol").toString();
    if (!code.isEmpty()) {
        if (key == "expiry")
            return QDate::fromString("20" + code.right(15).left(6), "yyyyMMdd").toString(Qt::ISODate);
        if (key == "strike")
            return QString::number(code.right(8).toInt() / 1000.0, 'f', 3);
        if (key == "right")
            return code.right(9).front() == 'C' ? "Call" : "Put";
        if (key == "spread")
            return QString::number(*marketdesk::number(row["nbbo_ask"]) - *marketdesk::number(row["nbbo_bid"]), 'f', 2);
        if (key == "implied_volatility") {
            const auto iv = marketdesk::number(row[key]);
            return iv ? QString::number(*iv * 100, 'f', 2) : QStringLiteral("unreported");
        }
    }
    const auto v = row.value(key);
    return v.isUndefined() || v.isNull() ? QStringLiteral("unreported") : v.toVariant().toString();
}
} // namespace

MarketDataConnections::MarketDataConnections(QWidget* parent, QNetworkAccessManager* network)
    : QWidget(parent),
      client_(network ? new services::QuantDataClient(*network, this) : new services::QuantDataClient(this)) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* filters = new QHBoxLayout;
    feature_ = new QComboBox(this);
    feature_->setObjectName("marketDataFeature");
    feature_->setAccessibleName(tr("Market data feature"));
    for (int i = 0; i < 3; ++i)
        feature_->addItem(marketdesk::feature_name(Feature(i)), i);
    filters->addWidget(feature_);
    symbol_ = new QLineEdit("SPY", this);
    symbol_->setObjectName("marketDataSymbol");
    symbol_->setAccessibleName(tr("US stock or ETF symbol"));
    symbol_->setMaxLength(8);
    symbol_->setMaximumWidth(104);
    filters->addWidget(symbol_);
    right_ = new QComboBox(this);
    right_->setObjectName("marketDataRight");
    right_->addItem(tr("Calls + puts"), QString());
    right_->addItem(tr("Calls"), "call");
    right_->addItem(tr("Puts"), "put");
    filters->addWidget(right_);
    expiry_ = new QLineEdit(this);
    expiry_->setObjectName("marketDataExpiry");
    expiry_->setMaxLength(10);
    expiry_->setPlaceholderText(tr("Expiry YYYY-MM-DD"));
    expiry_->setAccessibleName(tr("Optional expiry date"));
    expiry_->setMaximumWidth(195);
    filters->addWidget(expiry_);
    page_ = new QSpinBox(this);
    page_->setObjectName("marketDataPage");
    page_->setRange(1, 1000);
    page_->setPrefix(tr("Page "));
    filters->addWidget(page_);
    filters->addStretch();
    layout->addLayout(filters);
    auto* buttons = new QHBoxLayout;
    fetch_ = new QPushButton(this);
    fetch_->setObjectName("marketDataFetch");
    buttons->addWidget(fetch_);
    check_ = new QPushButton(tr("Test connections"), this);
    check_->setObjectName("marketDataCheck");
    check_->setProperty("fincept_agent_risk", "spend");
    check_->setToolTip(tr("With your provider selected and a saved token, request one page per feature. Three "
                          "read-only requests use your account quota."));
    buttons->addWidget(check_);
    preview_ = new QPushButton(tr("Review contract risk"), this);
    preview_->setObjectName("marketDataOrderPreview");
    preview_->setToolTip(tr("Open the order ticket with the contract identifier. The ticket checks its own account, "
                            "permissions and quote."));
    buttons->addWidget(preview_);
    buttons->addStretch();
    layout->addLayout(buttons);
    checks_ = new QTableWidget(3, 4, this);
    checks_->setObjectName("marketDataCapabilities");
    checks_->setHorizontalHeaderLabels({tr("Feature"), tr("Account check"), tr("Checked UTC"), tr("Evidence")});
    checks_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    checks_->verticalHeader()->hide();
    checks_->horizontalHeader()->setStretchLastSection(true);
    checks_->setColumnWidth(0, 248);
    checks_->setColumnWidth(1, 150);
    checks_->setColumnWidth(2, 200);
    checks_->setMaximumHeight(134);
    for (int i = 0; i < 3; ++i)
        checks_->setItem(i, 0, cell(marketdesk::feature_name(Feature(i))));
    layout->addWidget(checks_);
    stamp_ = new QLabel(this);
    stamp_->setObjectName("marketDataProvenance");
    stamp_->setTextFormat(Qt::PlainText);
    stamp_->setWordWrap(true);
    layout->addWidget(stamp_);
    rows_ = new QTableWidget(this);
    rows_->setObjectName("marketDataRows");
    rows_->setSelectionMode(QAbstractItemView::SingleSelection);
    rows_->setSelectionBehavior(QAbstractItemView::SelectRows);
    rows_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    rows_->setAlternatingRowColors(true);
    rows_->verticalHeader()->hide();
    rows_->setWordWrap(false);
    rows_->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    layout->addWidget(rows_, 1);
    detail_ = new QLabel(this);
    detail_->setObjectName("marketDataDetails");
    detail_->setWordWrap(true);
    detail_->setTextFormat(Qt::PlainText);
    detail_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(detail_);
    help_ = new QLabel(this);
    help_->setWordWrap(true);
    layout->addWidget(help_);
    connect(fetch_, &QPushButton::clicked, this, [this] { request(feature_->currentIndex()); });
    connect(check_, &QPushButton::clicked, this, &MarketDataConnections::run_checks);
    connect(rows_, &QTableWidget::itemSelectionChanged, this, &MarketDataConnections::controls);
    connect(preview_, &QPushButton::clicked, this, [this] {
        const auto* selected = rows_->item(rows_->currentRow(), 0);
        if (feature_->currentIndex() != int(Feature::Chain) || !selected ||
            !marketdesk::valid_contract(selected->text(), symbol()))
            return;
        EventBus::instance().publish("nav.switch_screen", {{"screen_id", "investment_desk"},
                                                           {"section", live_ ? "orders" : "paper_order"},
                                                           {"focus", selected->text()},
                                                           {"exclusive", true}});
    });
    connect(feature_, &QComboBox::currentIndexChanged, this, [this] {
        cancel();
        render();
    });
    const auto change_filters = [this] {
        const QSignalBlocker block(page_);
        page_->setValue(1);
        clear();
    };
    connect(symbol_, &QLineEdit::textChanged, this, change_filters);
    connect(right_, &QComboBox::currentIndexChanged, this, change_filters);
    connect(expiry_, &QLineEdit::textChanged, this, change_filters);
    connect(page_, &QSpinBox::valueChanged, this, &MarketDataConnections::clear);
    connect(client_, &services::QuantDataClient::research_received, this, &MarketDataConnections::result);
    connect(client_, &services::QuantDataClient::request_failed, this, &MarketDataConnections::fail);
    clock_ = new QTimer(this);
    clock_->setInterval(1000);
    connect(clock_, &QTimer::timeout, this, [this] {
        if (!isVisible())
            return;
        if (live_ && SecureStorage::instance().generation() != credential_generation_) {
            const auto key = client_->has_api_key();
            set_source(true, key.is_ok() && key.value());
        } else
            update_stamp();
    });
    clock_->start();
    clear();
}
QString MarketDataConnections::symbol() const {
    return symbol_->text().trimmed().toUpper();
}
void MarketDataConnections::open(Feature feature, const QString& ticker) {
    if (!ticker.trimmed().isEmpty())
        symbol_->setText(ticker.trimmed().toUpper());
    feature_->setCurrentIndex(int(feature));
}
void MarketDataConnections::set_source(bool live, bool has_key) {
    auto generation = live ? SecureStorage::instance().generation() : 0;
    if (live_ == live && has_key_ == has_key && generation == credential_generation_)
        return;
    live_ = live;
    has_key_ = has_key;
    credential_generation_ = generation;
    clear();
}
void MarketDataConnections::cancel() {
    client_->cancel();
    pending_ = -1;
    testing_ = false;
    controls();
}
void MarketDataConnections::clear() {
    cancel();
    snapshots_ = {};
    for (int i = 0; i < 3; ++i)
        describe_check(i, "UNVERIFIED",
                       !live_     ? tr("Select Unusual Whales to test account access.")
                       : has_key_ ? tr("Awaiting explicit request.")
                                  : tr("Save an API token in this profile."));
    render();
}
void MarketDataConnections::controls() {
    const bool ready = pending_ < 0;
    fetch_->setText(live_ ? tr("Request snapshot") : tr("Load sample"));
    fetch_->setProperty("fincept_agent_risk", live_ ? QStringLiteral("spend") : QString());
    fetch_->setEnabled(ready && (!live_ || has_key_));
    check_->setEnabled(ready && live_ && has_key_);
    const auto* selected = rows_->item(rows_->currentRow(), 0);
    const bool chain = feature_->currentIndex() == int(Feature::Chain);
    right_->setVisible(chain);
    expiry_->setVisible(chain);
    page_->setVisible(live_ && chain);
    preview_->setText(live_ ? tr("Review contract risk") : tr("Open paper ticket"));
    preview_->setVisible(chain);
    selection_details();
    preview_->setEnabled(ready && chain && selected && marketdesk::valid_contract(selected->text(), symbol()));
}
void MarketDataConnections::run_checks() {
    if (pending_ >= 0 || !live_ || !has_key_)
        return;
    clear();
    testing_ = true;
    request(0);
}
void MarketDataConnections::request(int index) {
    if (pending_ >= 0 || (live_ && !has_key_))
        return;
    static const QRegularExpression us_symbol(QStringLiteral("^[A-Z][A-Z0-9.]{0,5}$"));
    if (!us_symbol.match(symbol()).hasMatch()) {
        testing_ = false;
        describe_check(index, "UNVERIFIED", tr("Enter a US-listed symbol."));
        return;
    }
    const bool chain = index == int(Feature::Chain);
    const auto date = expiry_->text().trimmed();
    if (chain && !date.isEmpty() && !QDate::fromString(date, "yyyy-MM-dd").isValid()) {
        testing_ = false;
        describe_check(index, "UNVERIFIED", tr("Enter a valid expiry in YYYY-MM-DD format or leave it blank."));
        controls();
        return;
    }
    pending_ = index;
    snapshots_[index].reset();
    render();
    controls();
    if (!live_) {
        auto data = marketdesk::fixture(Feature(index), symbol());
        if (chain) {
            QJsonArray filtered;
            for (const auto row : data["data"].toArray()) {
                const auto r = row.toObject();
                if (!date.isEmpty() && date != value(r, "expiry"))
                    continue;
                if (right_->currentIndex() && right_->currentData().toString() != value(r, "right").toLower())
                    continue;
                filtered.append(row);
            }
            data["data"] = filtered;
        }
        result(data);
        return;
    }
    describe_check(index, "UNVERIFIED", tr("Checking access…"));
    const auto op = marketdesk::endpoint(Feature(index));
    for (const auto& dataset : unusualwhales::datasets()) {
        if (dataset.path != op)
            continue;
        unusualwhales::Inputs inputs{{"limit", "25"}};
        inputs.insert(index == int(Feature::Flow) ? "ticker_symbol" : "ticker", symbol());
        if (chain) {
            inputs.insert("page", QString::number(page_->value() - 1));
            if (right_->currentIndex())
                inputs.insert("option_type", right_->currentData().toString());
            if (!date.isEmpty())
                inputs.insert("expiry", date);
        }
        const auto req = unusualwhales::request_for(dataset, inputs);
        if (!req.error.isEmpty()) {
            fail(req.error);
            return;
        }
        client_->fetch_research(req.url);
        return;
    }
    fail(tr("Endpoint is unavailable in the bundled provider catalog."));
}
void MarketDataConnections::result(const QJsonObject& data) {
    if (pending_ < 0)
        return;
    const int index = pending_;
    auto snap = marketdesk::inspect(Feature(index), symbol(), data, QDateTime::currentDateTimeUtc(), !live_);
    if (!live_ && snap.rows.isEmpty())
        snap.reason = tr("No local example matches these filters. Account permissions unverified.");
    describe_check(index, snap.check, snap.reason, snap.received_utc);
    snapshots_[index] = std::move(snap);
    pending_ = -1;
    if (testing_ && index < 2) {
        request(index + 1);
        return;
    }
    testing_ = false;
    render();
}
void MarketDataConnections::fail(const QString& detail) {
    if (pending_ < 0)
        return;
    const int index = pending_;
    const int http = client_->last_http_status();
    const auto now = QDateTime::currentDateTimeUtc();
    if (http == 401) {
        snapshots_ = {};
        for (int i = 0; i < 3; ++i)
            describe_check(i, "UNVERIFIED", tr("Credential expired or rejected. Replace it and test again."));
    }
    describe_check(index, "FAIL", detail, now);
    pending_ = -1;
    // Only a feature-specific denial allows continuing a batch. Other failures
    // (including throttling and disconnect) require another operator request.
    if (testing_ && http == 403 && index < 2) {
        request(index + 1);
        return;
    }
    testing_ = false;
    render();
}
void MarketDataConnections::describe_check(int index, const QString& state, const QString& detail, QDateTime when) {
    checks_->setItem(index, 1, cell(state));
    checks_->setItem(index, 2, cell(when.isValid() ? utc(when) : QStringLiteral("—")));
    checks_->setItem(index, 3, cell(detail));
}
void MarketDataConnections::render() {
    const auto feature = Feature(feature_->currentIndex());
    const auto& snap = snapshots_[int(feature)];
    const auto fields = columns(feature);
    QStringList names;
    for (const auto& f : fields)
        names << f.label;
    rows_->clear();
    rows_->setColumnCount(names.size());
    rows_->setHorizontalHeaderLabels(names);
    rows_->setRowCount(snap ? snap->rows.size() : 0);
    if (snap)
        for (int r = 0; r < snap->rows.size(); ++r) {
            const auto row = snap->rows.at(r).toObject();
            for (int c = 0; c < fields.size(); ++c) {
                const auto key = fields[c].key;
                rows_->setItem(r, c,
                               cell(key == "quote_status"
                                        ? marketdesk::freshness(!live_, marketdesk::observed_at(feature, row),
                                                                QDateTime::currentDateTimeUtc(), true)
                                        : value(row, key)));
            }
        }
    rows_->resizeColumnsToContents();
    if (rows_->rowCount())
        rows_->selectRow(0);
    for (int i = 0; i < rows_->columnCount(); ++i)
        rows_->setColumnWidth(i, rows_->columnWidth(i) + 8);
    if (feature == Feature::Chain)
        help_->setText(tr("Bid and ask are quoted prices to sell and buy. Missing quote time means STALE (age "
                          "unknown). Trade IV is annualized implied volatility at the last trade. Delta is "
                          "option-price change per $1 underlying move; gamma is delta change per $1. Theta describes "
                          "time decay, vega sensitivity to volatility. Quote, Greek and trade clocks differ. Size and "
                          "quote age require separate evidence before execution. Page limited to 25 provider rows."));
    else if (feature == Feature::Flow)
        help_->setText(tr("Each flow alert groups reported option trades under a provider rule. DELAYED marks an "
                          "unconfirmed feed delay even when the alert is recent. A premium print does not identify the "
                          "trader’s complete position. Showing up to 25 matching alerts."));
    else
        help_->setText(tr("Gamma exposure is the provider’s model of sensitivity to a 1% underlying move. Call and put "
                          "estimates use open interest. Showing up to 25 strikes on the first provider page."));
    controls();
    update_stamp();
}
void MarketDataConnections::selection_details() {
    const auto feature = Feature(feature_->currentIndex());
    const auto& snap = snapshots_[int(feature)];
    const int row = rows_->currentRow();
    if (!snap || row < 0 || row >= snap->rows.size()) {
        detail_->clear();
        return;
    }
    const auto r = snap->rows.at(row).toObject();
    if (feature != Feature::Chain) {
        detail_->setText(tr("%1 · %2").arg(marketdesk::feature_name(feature), marketdesk::endpoint(feature)));
        return;
    }
    const double bid = *marketdesk::number(r["nbbo_bid"]), ask = *marketdesk::number(r["nbbo_ask"]);
    detail_->setText(tr("%1  ·  %2 %3 $%4  ·  %5 expiry\nBid $%6   /   Ask $%7     Spread $%8 (%9% of ask)   ·   Quote "
                        "%10   ·   Greeks %11   ·   Last trade %12")
                         .arg(live_ ? tr("UW RESEARCH") : tr("SAMPLE"), symbol(), value(r, "right"), value(r, "strike"),
                              value(r, "expiry"), QString::number(bid, 'f', 2), QString::number(ask, 'f', 2),
                              value(r, "spread"), QString::number(100 * (ask - bid) / ask, 'f', 2),
                              value(r, "quote_timestamp"), value(r, "greek_timestamp"), value(r, "last_tape_time")));
}
void MarketDataConnections::update_stamp() {
    const auto f = Feature(feature_->currentIndex());
    const auto& snap = snapshots_[int(f)];
    const auto now = QDateTime::currentDateTimeUtc();
    if (f == Feature::Chain && snap) {
        // Age labels must keep moving while a discretionary trader reads the chain.
        const auto fields = columns(f);
        const auto quote_status_column =
            std::find_if(fields.cbegin(), fields.cend(), [](const Column& c) { return c.key == "quote_status"; }) -
            fields.cbegin();
        for (int r = 0; r < rows_->rowCount() && r < snap->rows.size(); ++r) {
            const auto t = marketdesk::observed_at(f, snap->rows[r].toObject());
            if (auto* item = rows_->item(r, quote_status_column))
                item->setText(marketdesk::freshness(!live_, t, now, true));
        }
    }
    const auto status =
        !live_  ? QStringLiteral("SAMPLE")
        : !snap ? QStringLiteral("UNVERIFIED")
                : marketdesk::freshness(
                      false, snap->any_unstamped ? QDateTime{} : (f == Feature::Chain ? snap->oldest : snap->latest),
                      now, f == Feature::Chain);
    const auto time = snap ? snap->latest : QDateTime{};
    stamp_->setText(tr("%1 · %2 · %3 · Observed %4 · Received %5 · Session %6 · NYSE now %7")
                        .arg(status, live_ ? tr("Unusual Whales REST") : tr("Local training fixture"), symbol(),
                             utc(time), utc(snap ? snap->received_utc : QDateTime{}), session(time), session(now)));
}
} // namespace fincept::screens
