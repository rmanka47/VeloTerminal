#include "screens/options_flow/OptionsFlowScreen.h"

#include "core/market/MarketSessions.h"
#include "screens/options_flow/MarketDataConnections.h"
#include "screens/options_flow/OptionsFlowChart.h"
#include "screens/options_flow/UnusualWhalesAccountPanel.h"
#include "screens/options_flow/UnusualWhalesExplorer.h"
#include "screens/options_flow/UnusualWhalesIndicatorChart.h"
#include "screens/options_flow/UnusualWhalesStream.h"
#include "services/quant_data/QuantDataClient.h"
#include "ui/theme/Theme.h"

#include <QAbstractItemView>
#include <QCheckBox>
#include <QComboBox>
#include <QDateEdit>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QHideEvent>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPushButton>
#include <QResizeEvent>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QTabBar>
#include <QTableWidget>
#include <QTimeZone>
#include <QTimer>
#include <QVBoxLayout>

namespace fincept::screens {
namespace {

enum FlowView {
    AlertsView,
    GammaView,
    PremiumView,
    ExplorerView,
    StreamView,
    AccountView,
    IndicatorView,
    ConnectionsView
};

QString flow_text(const QString& value) {
    return value.isEmpty() ? QStringLiteral("—") : value;
}

QString flow_amount(const std::optional<double>& value, int precision = 2) {
    return value ? QLocale().toString(*value, 'f', precision) : QStringLiteral("—");
}

QString flow_dollars(const std::optional<double>& value) {
    return value ? QStringLiteral("$") + flow_amount(value) : QStringLiteral("—");
}

QString flow_count(const std::optional<qint64>& value) {
    return value ? QLocale().toString(*value) : QStringLiteral("—");
}

QWidget* flow_field(const QString& label, QWidget* control, QWidget* parent) {
    auto* field = new QWidget(parent);
    auto* layout = new QVBoxLayout(field);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(4);
    auto* caption = new QLabel(label, field);
    caption->setObjectName(QStringLiteral("dimLabel"));
    caption->setBuddy(control);
    layout->addWidget(caption);
    layout->addWidget(control);
    return field;
}

} // namespace

OptionsFlowScreen::OptionsFlowScreen(QWidget* parent) : QWidget(parent), client_(new services::QuantDataClient(this)) {
    build_ui();
    connect(client_, &services::QuantDataClient::response_received, this, [this](const quantdata::FlowPage& page) {
        if (loading_ && live() && views_->currentIndex() == AlertsView)
            accept_page(page);
    });
    connect(client_, &services::QuantDataClient::request_failed, this, [this](const QString& message) {
        if (loading_ && live())
            show_failure(message);
    });
    connect(client_, &services::QuantDataClient::analytics_received, this,
            [this](const quantdata::AnalyticsPage& page) {
                if (loading_ && live() && chart_view())
                    accept_analytics(page);
            });
    connect(views_, &QTabBar::currentChanged, this, &OptionsFlowScreen::switch_view);
    connect(exact_expiry_, &QCheckBox::toggled, this, [this](bool on) {
        expiration_->setEnabled(on);
        reset_view();
    });
    connect(expiration_, &QDateEdit::dateChanged, this, &OptionsFlowScreen::reset_view);
    connect(source_, &QComboBox::currentIndexChanged, this, &OptionsFlowScreen::reset_view);
    connect(session_, &QDateEdit::dateChanged, this, [this](QDate date) {
        const QSignalBlocker block(expiration_);
        expiration_->setMinimumDate(date);
        if (!exact_expiry_->isChecked())
            expiration_->setDate(date.addDays((5 - date.dayOfWeek() + 7) % 7));
        reset_view();
    });
    connect(ticker_, &QLineEdit::textChanged, this, &OptionsFlowScreen::reset_view);
    connect(premium_, &QDoubleSpinBox::valueChanged, this, &OptionsFlowScreen::reset_view);
    connect(week_, &QCheckBox::toggled, this, &OptionsFlowScreen::reset_view);
    connect(sweeps_, &QCheckBox::toggled, this, &OptionsFlowScreen::reset_view);
    timer_ = new QTimer(this);
    timer_->setInterval(30000);
    connect(automatic_, &QCheckBox::toggled, this, [this](bool enabled) {
        if (enabled)
            timer_->start();
        else
            timer_->stop();
    });
    connect(timer_, &QTimer::timeout, this, [this] {
        if (!isVisible() || window()->isMinimized()) {
            automatic_->setChecked(false);
            return;
        }
        if (!loading_ && automatic_->isChecked() && live() && has_key_)
            request_page(false);
    });
    connect(refresh_, &QPushButton::clicked, this, [this] { request_page(false); });
    connect(more_, &QPushButton::clicked, this, [this] { request_page(true); });
    connect(key_, &QPushButton::clicked, this, &OptionsFlowScreen::manage_key);
    connect(table_, &QTableWidget::itemSelectionChanged, this, &OptionsFlowScreen::show_selection);
    auto* age_timer = new QTimer(this);
    age_timer->setInterval(5000);
    connect(age_timer, &QTimer::timeout, this, [this] {
        if (isVisible())
            update_provenance();
    });
    age_timer->start();
    for (auto* child : findChildren<services::QuantDataClient*>()) {
        if (child == client_ || connections_->isAncestorOf(qobject_cast<QWidget*>(child->parent())))
            continue;
        connect(child, &services::QuantDataClient::research_received, this, [this](const QJsonObject&) {
            // Explorer records can be financial observations, metadata or account objects.
            // The receipt says nothing about the time of any quote, print or Greek in them.
            received_ = QDateTime::currentDateTimeUtc();
            observed_ = {};
            source_failed_ = false;
            update_provenance();
        });
        connect(child, &services::QuantDataClient::request_failed, this, [this] {
            source_failed_ = true;
            update_provenance();
        });
    }
    connect(stream_, &UnusualWhalesStream::latest_event, this, [this](QDateTime observed, QDateTime received) {
        if (views_->currentIndex() != StreamView)
            return;
        observed_ = observed;
        received_ = received;
        stream_clock_ = true;
        source_failed_ = false;
        update_provenance();
    });
    connect(stream_, &UnusualWhalesStream::session_ended, this, [this] {
        if (views_->currentIndex() == StreamView) {
            source_failed_ = true;
            update_provenance();
        }
    });
    reset_view();
}

void OptionsFlowScreen::build_ui() {
    setObjectName(QStringLiteral("optionsFlowScreen"));
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(14, 12, 14, 12);
    root->setSpacing(8);

    auto* title = new QLabel(tr("Options Flow"), this);
    const auto style_title = [title] {
        title->setStyleSheet(
            QStringLiteral("font-size: %1px; font-weight: 600; color: %2;").arg(ui::fonts::px(4), ui::colors::AMBER()));
    };
    connect(&ui::ThemeManager::instance(), &ui::ThemeManager::theme_changed, title, style_title);
    style_title();
    root->addWidget(title);
    views_ = new QTabBar(this);
    views_->setObjectName(QStringLiteral("flowViews"));
    views_->setAccessibleName(tr("Options Flow views"));
    views_->setExpanding(false);
    views_->addTab(tr("Flow Alerts"));
    views_->setTabToolTip(AlertsView, tr("Unusual Whales groups option trades that trigger an alert rule."));
    views_->addTab(tr("Price && Gamma"));
    views_->addTab(tr("Net Premium"));
    views_->setTabToolTip(PremiumView, tr("Running totals of ask-side minus bid-side premium for calls and puts."));
    views_->addTab(tr("Data Explorer"));
    views_->addTab(tr("Live Stream"));
    views_->addTab(tr("Account Tools"));
    views_->setTabToolTip(
        AccountView,
        tr("Manage Unusual Whales watchlists and custom alerts. Browse existing account data in Data Explorer."));
    views_->addTab(tr("Indicator Charts"));
    views_->setTabToolTip(IndicatorView, tr("Add Unusual Whales studies and technical indicators to a price chart."));
    views_->addTab(tr("Market Data"));
    views_->setTabToolTip(ConnectionsView,
                          tr("Test provider access and inspect flow alerts, current contract quotes and gamma."));
    root->addWidget(views_);
    provenance_ = new QLabel(this);
    provenance_->setTextFormat(Qt::PlainText);
    provenance_->setObjectName("optionsFlowProvenance");
    provenance_->setWordWrap(true);
    root->addWidget(provenance_);

    auto* actions = new QHBoxLayout;
    auto* source_caption = new QLabel(tr("Source"), this);
    source_ = new QComboBox(this);
    source_->setObjectName(QStringLiteral("flowSource"));
    source_->addItem(tr("Sample data"));
    source_->addItem(QStringLiteral("Unusual Whales"));
    source_caption->setBuddy(source_);
    actions->addWidget(source_caption);
    actions->addWidget(source_);
    key_ = new QPushButton(tr("API token…"), this);
    key_->setObjectName(QStringLiteral("flowKey"));
    actions->addWidget(key_);
    actions->addStretch();
    automatic_ = new QCheckBox(tr("Refresh every 30 s"), this);
    automatic_->setObjectName(QStringLiteral("flowAutoRefresh"));
    automatic_->setProperty("fincept_agent_risk", QStringLiteral("spend"));
    automatic_->setToolTip(
        tr("Request the first page every 30 seconds while this screen is visible. Provider usage applies."));
    actions->addWidget(automatic_);
    refresh_ = new QPushButton(tr("Refresh"), this);
    refresh_->setObjectName(QStringLiteral("flowRefresh"));
    actions->addWidget(refresh_);
    root->addLayout(actions);

    session_ = new QDateEdit(this);
    session_->setObjectName(QStringLiteral("flowSession"));
    session_->setCalendarPopup(true);
    session_->setDisplayFormat(QStringLiteral("yyyy-MM-dd"));
    const auto today = quantdata::today_eastern();
    const auto weekday = today.dayOfWeek();
    session_->setMaximumDate(today);
    session_->setDate(weekday > 5 ? today.addDays(5 - weekday) : today);
    ticker_ = new QLineEdit(this);
    ticker_->setObjectName(QStringLiteral("flowTicker"));
    ticker_->setPlaceholderText(tr("All tickers"));
    ticker_->setClearButtonEnabled(true);
    premium_ = new QDoubleSpinBox(this);
    premium_->setObjectName(QStringLiteral("flowPremium"));
    premium_->setDecimals(2);
    premium_->setRange(0.0, 99999999999.99);
    premium_->setSingleStep(10000);
    premium_->setGroupSeparatorShown(true);
    premium_->setSpecialValueText(tr("Any"));
    week_ = new QCheckBox(tr("Expires this week"), this);
    week_->setObjectName(QStringLiteral("flowWeek"));
    week_->setToolTip(tr("Include contracts expiring in the week of the selected session."));
    sweeps_ = new QCheckBox(tr("Sweeps only"), this);
    sweeps_->setObjectName(QStringLiteral("flowSweepsOnly"));
    sweeps_->setToolTip(tr("Limit alerts to activity that Unusual Whales flags as containing a sweep."));
    auto* expiry_controls = new QWidget(this);
    auto* expiry_layout = new QHBoxLayout(expiry_controls);
    expiry_layout->setContentsMargins(0, 0, 0, 0);
    exact_expiry_ = new QCheckBox(tr("Specific date"), expiry_controls);
    exact_expiry_->setObjectName(QStringLiteral("flowExactExpiry"));
    exact_expiry_->setToolTip(tr("Select an expiration to request its open-interest gamma exposure."));
    expiration_ = new QDateEdit(expiry_controls);
    expiration_->setObjectName(QStringLiteral("flowExpiration"));
    expiration_->setAccessibleName(tr("Exact contract expiration"));
    expiration_->setCalendarPopup(true);
    expiration_->setDisplayFormat(QStringLiteral("yyyy-MM-dd"));
    expiration_->setMinimumDate(session_->date());
    expiration_->setDate(session_->date().addDays((5 - session_->date().dayOfWeek() + 7) % 7));
    expiration_->setEnabled(false);
    expiry_layout->addWidget(exact_expiry_);
    expiry_layout->addWidget(expiration_);
    fields_ = {flow_field(tr("Session date (ET)"), session_, this),        flow_field(tr("Ticker"), ticker_, this),
               flow_field(tr("Min. premium (USD)"), premium_, this),       flow_field(tr("Expiration"), week_, this),
               flow_field(tr("Expiration filter"), expiry_controls, this), flow_field(tr("Activity"), sweeps_, this)};
    filters_ = new QGridLayout;
    filters_->setContentsMargins(0, 0, 0, 0);
    filters_->setHorizontalSpacing(12);
    filters_->setVerticalSpacing(6);
    root->addLayout(filters_);
    arrange_filters(false);

    status_ = new QLabel(this);
    status_->setObjectName(QStringLiteral("flowStatus"));
    status_->setWordWrap(true);
    status_->setTextFormat(Qt::PlainText);
    root->addWidget(status_);

    table_ = new QTableWidget(0, 9, this);
    table_->setObjectName(QStringLiteral("flowTable"));
    table_->setAccessibleName(tr("Rule-triggered options flow alerts"));
    table_->setHorizontalHeaderLabels({tr("Time (ET)"), tr("Ticker"), tr("Type"), tr("Strike ($)"), tr("Expiration"),
                                       tr("Contracts"), tr("Price ($)"), tr("Total premium ($)"), tr("Alert rule")});
    table_->verticalHeader()->hide();
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setAlternatingRowColors(true);
    table_->setShowGrid(false);
    table_->setWordWrap(false);
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    table_->horizontalHeader()->setStretchLastSection(true);
    table_->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    const std::array<int, 9> widths{139, 81, 68, 112, 125, 105, 108, 142, 108};
    for (int i = 0; i < table_->columnCount(); ++i) {
        table_->setColumnWidth(i, widths[static_cast<std::size_t>(i)]);
        if (i == 3 || (i >= 5 && i <= 7))
            table_->horizontalHeaderItem(i)->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
    }
    contents_ = new QStackedWidget(this);
    chart_ = new OptionsFlowChart(contents_);
    contents_->addWidget(table_);
    contents_->addWidget(chart_);
    explorer_ = new UnusualWhalesExplorer(contents_);
    contents_->addWidget(explorer_);
    stream_ = new UnusualWhalesStream(contents_);
    contents_->addWidget(stream_);
    account_ = new UnusualWhalesAccountPanel(contents_);
    contents_->addWidget(account_);
    indicators_ = new UnusualWhalesIndicatorChart(contents_);
    contents_->addWidget(indicators_);
    connections_ = new MarketDataConnections(contents_);
    contents_->addWidget(connections_);
    connect(account_, &UnusualWhalesAccountPanel::inspect_dataset, this, [this](const QString& path) {
        views_->setCurrentIndex(ExplorerView);
        explorer_->select_operation(path);
    });
    root->addWidget(contents_, 1);

    auto* page_bar = new QHBoxLayout;
    timestamps_ = new QLabel(this);
    timestamps_->setObjectName(QStringLiteral("flowTimestamps"));
    timestamps_->setWordWrap(true);
    timestamps_->setTextFormat(Qt::PlainText);
    page_bar->addWidget(timestamps_, 1);
    more_ = new QPushButton(tr("Load more"), this);
    more_->setObjectName(QStringLiteral("flowMore"));
    page_bar->addWidget(more_);
    root->addLayout(page_bar);

    details_ = new QLabel(this);
    details_->setObjectName(QStringLiteral("flowDetails"));
    details_->setTextFormat(Qt::PlainText);
    details_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    details_->setWordWrap(true);
    root->addWidget(details_);
}

void OptionsFlowScreen::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    const bool narrow = event->size().width() < 680;
    if (filters_ && narrow != narrow_)
        arrange_filters(narrow);
}

void OptionsFlowScreen::hideEvent(QHideEvent* event) {
    automatic_->setChecked(false);
    if (loading_ && live())
        reset_view();
    explorer_->cancel();
    stream_->stop();
    account_->cancel();
    indicators_->cancel();
    connections_->cancel();
    QWidget::hideEvent(event);
}

void OptionsFlowScreen::arrange_filters(bool narrow) {
    narrow_ = narrow;
    QList<int> visible;
    switch (views_->currentIndex()) {
        case AlertsView:
            visible = {0, 1, 2, 3, 5};
            break;
        case GammaView:
            visible = {0, 1, 4};
            break;
        case PremiumView:
            visible = {0, 1};
            break;
    }
    const int columns = narrow ? 2 : static_cast<int>(visible.size());
    for (int i = 0; i < static_cast<int>(fields_.size()); ++i) {
        auto* field = fields_[static_cast<std::size_t>(i)];
        filters_->removeWidget(field);
        field->setVisible(visible.contains(i));
        filters_->setColumnStretch(i, i < columns ? 1 : 0);
    }
    for (int i = 0; i < visible.size(); ++i) {
        const int span = views_->currentIndex() == GammaView && narrow && i == 2 ? 2 : 1;
        filters_->addWidget(fields_[static_cast<std::size_t>(visible[i])], i / columns, i % columns, 1, span);
    }
}

bool OptionsFlowScreen::chart_view() const {
    return views_->currentIndex() == GammaView || views_->currentIndex() == PremiumView;
}

quantdata::AnalyticsKind OptionsFlowScreen::chart_kind() const {
    return views_->currentIndex() == GammaView ? quantdata::AnalyticsKind::Gamma : quantdata::AnalyticsKind::Drift;
}

quantdata::AnalyticsQuery OptionsFlowScreen::chart_query() const {
    const auto ticker = ticker_->text().trimmed().toUpper();
    return {ticker.isEmpty() ? QStringLiteral("SPY") : ticker, session_->date(),
            views_->currentIndex() == GammaView && exact_expiry_->isChecked() ? expiration_->date() : QDate{}};
}

void OptionsFlowScreen::switch_view() {
    const bool analytics = chart_view();
    const bool standalone = views_->currentIndex() >= ExplorerView;
    explorer_->cancel();
    stream_->stop();
    account_->cancel();
    indicators_->cancel();
    connections_->cancel();
    if (views_->currentIndex() == ConnectionsView)
        contents_->setCurrentWidget(connections_);
    else if (views_->currentIndex() == IndicatorView)
        contents_->setCurrentWidget(indicators_);
    else if (views_->currentIndex() == AccountView)
        contents_->setCurrentWidget(account_);
    else if (views_->currentIndex() == StreamView)
        contents_->setCurrentWidget(stream_);
    else if (views_->currentIndex() == ExplorerView)
        contents_->setCurrentWidget(explorer_);
    else if (analytics)
        contents_->setCurrentWidget(chart_);
    else
        contents_->setCurrentWidget(table_);
    ticker_->setPlaceholderText(analytics ? tr("SPY (default)") : tr("All tickers"));
    more_->setVisible(!analytics && !standalone);
    details_->setVisible(!analytics && !standalone);
    status_->setVisible(!standalone);
    timestamps_->setVisible(!standalone);
    arrange_filters(narrow_);
    reset_view();
}

void OptionsFlowScreen::open_indicator_chart(const QString& ticker) {
    if (!ticker.trimmed().isEmpty())
        indicators_->set_ticker(ticker);
    views_->setCurrentIndex(IndicatorView);
}

bool OptionsFlowScreen::open_section(const QString& section, const QString& focus) {
    if (section == "connections" || section == "flow" || section == "chain" || section == "gamma") {
        views_->setCurrentIndex(ConnectionsView);
        auto feature = section == "chain"   ? marketdesk::Feature::Chain
                       : section == "gamma" ? marketdesk::Feature::Gamma
                                            : marketdesk::Feature::Flow;
        connections_->open(feature, focus);
        return true;
    }
    if (section == QStringLiteral("dataset_preview")) {
        // Energy Intelligence uses its own operator-managed gateway. The catalog preview is credential-free.
        source_->setCurrentIndex(0);
        views_->setCurrentIndex(ExplorerView);
        explorer_->select_operation(focus);
        return true;
    }
    if (section != QStringLiteral("indicators"))
        return false;
    open_indicator_chart(focus);
    return true;
}

bool OptionsFlowScreen::live() const {
    return source_->currentIndex() == 1;
}

quantdata::FlowQuery OptionsFlowScreen::query() const {
    return {session_->date(), ticker_->text().trimmed().toUpper(), premium_->value(), week_->isChecked(),
            sweeps_->isChecked()};
}

void OptionsFlowScreen::reset_view() {
    automatic_->setChecked(false);
    loading_ = false;
    client_->cancel();
    append_ = false;
    cursor_ = {};
    used_cursors_.clear();
    trades_.clear();
    displayed_ids_.clear();
    latest_trade_ = {};
    table_->setRowCount(0);
    details_->clear();
    timestamps_->clear();
    if (chart_view())
        chart_->show_message(QString());
    const auto stored = live() ? client_->has_api_key() : Result<bool>::ok(false);
    has_key_ = stored.is_ok() && stored.value();
    key_->setEnabled(stored.is_ok());
    explorer_->set_source(live(), has_key_);
    stream_->set_source(live(), has_key_);
    account_->set_source(live());
    indicators_->set_source(live(), has_key_);
    connections_->set_source(live(), has_key_);
    observed_ = {};
    received_ = {};
    source_failed_ = false;
    stream_clock_ = false;
    provenance_->setVisible(views_->currentIndex() != ConnectionsView);
    update_provenance();
    if (views_->currentIndex() >= ExplorerView) {
        if (stored.is_err()) {
            status_->setText(QString::fromStdString(stored.error()));
            status_->show();
        } else {
            status_->hide();
        }
        update_controls();
        return;
    }
    if (!live()) {
        request_page(false);
        return;
    }
    if (chart_view()) {
        status_->setText(tr("Unusual Whales · %1").arg(chart_query().ticker));
        if (stored.is_err())
            chart_->show_message(QString::fromStdString(stored.error()));
        else if (!has_key_)
            chart_->show_message(tr("Add your Unusual Whales API token to load this chart."));
        else
            chart_->show_message(tr("Refresh to request a chart for these filters."));
    } else if (stored.is_err()) {
        status_->setText(QString::fromStdString(stored.error()));
    } else {
        status_->setText(has_key_ ? tr("Unusual Whales · Refresh to request matching flow alerts.")
                                  : tr("Unusual Whales · Add your API token to request flow alerts."));
    }
    update_controls();
}

void OptionsFlowScreen::request_page(bool append) {
    if (views_->currentIndex() >= ExplorerView || loading_ || (append && cursor_.isEmpty()) || (live() && !has_key_))
        return;
    append_ = append;
    if (append)
        automatic_->setChecked(false);
    else if (automatic_->isChecked())
        timer_->start();
    if (!append) {
        observed_ = {};
        received_ = {};
        source_failed_ = false;
        update_provenance();
        cursor_ = {};
        used_cursors_.clear();
        trades_.clear();
        displayed_ids_.clear();
        latest_trade_ = {};
        table_->setRowCount(0);
        details_->clear();
        timestamps_->clear();
    }
    loading_ = true;
    update_controls();
    if (chart_view()) {
        const auto kind = chart_kind();
        const auto request = chart_query();
        if (!live()) {
            accept_analytics(quantdata::sample_analytics(kind, request));
            return;
        }
        status_->setText(tr("Unusual Whales · %1").arg(request.ticker));
        chart_->show_message(tr("Loading chart data…"));
        client_->fetch_analytics(kind, request);
        return;
    }
    if (!live()) {
        accept_page(quantdata::sample_page(query(), cursor_));
        return;
    }
    status_->setText(append ? tr("Unusual Whales · Loading more alerts…")
                            : tr("Unusual Whales · Requesting flow alerts…"));
    client_->fetch(query(), cursor_);
}

void OptionsFlowScreen::accept_page(const quantdata::FlowPage& page) {
    if (!page.error.isEmpty()) {
        show_failure(page.error);
        return;
    }
    if (append_)
        used_cursors_.insert(QJsonDocument(cursor_).toJson(QJsonDocument::Compact));
    cursor_ = page.next_cursor;
    if (!cursor_.isEmpty() && used_cursors_.contains(QJsonDocument(cursor_).toJson(QJsonDocument::Compact)))
        cursor_ = {};

    const int first = trades_.size();
    for (const auto& trade : page.trades) {
        if (!trade.dedupe_key.isEmpty()) {
            if (displayed_ids_.contains(trade.dedupe_key))
                continue;
            displayed_ids_.insert(trade.dedupe_key);
        }
        trades_.append(trade);
        if (trade.trade_time.isValid() && (!latest_trade_.isValid() || trade.trade_time > latest_trade_))
            latest_trade_ = trade.trade_time;
    }
    table_->setRowCount(trades_.size());
    for (int i = first; i < trades_.size(); ++i) {
        const auto& t = trades_[i];
        const QStringList values{flow_text(t.trade_time.toString(QStringLiteral("HH:mm:ss.zzz"))),
                                 flow_text(t.ticker),
                                 flow_text(t.contract_type),
                                 flow_amount(t.strike, 3),
                                 flow_text(t.expiration.toString(Qt::ISODate)),
                                 flow_count(t.size),
                                 flow_amount(t.option_price, 4),
                                 flow_amount(t.premium),
                                 flow_text(t.alert_rule)};
        for (int col = 0; col < values.size(); ++col) {
            auto* cell = new QTableWidgetItem(values[col]);
            cell->setToolTip(values[col]);
            if (col == 3 || (col >= 5 && col <= 7))
                cell->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            table_->setItem(i, col, cell);
        }
    }
    if (!trades_.isEmpty() && table_->currentRow() < 0)
        table_->selectRow(0);

    QString count;
    if (trades_.isEmpty())
        count = tr("No matching alerts");
    else if (trades_.size() == 1)
        count = tr("1 alert loaded");
    else
        count = tr("%1 alerts loaded").arg(QLocale().toString(trades_.size()));
    const auto source = live() ? tr("Unusual Whales") : tr("Fictional sample");
    QString summary = tr("%1 · %2 · Alerts group option trades by rule.").arg(source, count);
    if (!page.paging_note.isEmpty())
        summary += QLatin1Char(' ') + page.paging_note;
    status_->setText(summary);
    observed_ = latest_trade_;
    received_ = QDateTime::currentDateTimeUtc();
    source_failed_ = false;
    update_provenance();
    const QString latest =
        latest_trade_.isValid() ? latest_trade_.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")) : QStringLiteral("—");
    const QString read_at = QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    timestamps_->setText((live() ? tr("Latest alert (ET)  %1     •     Retrieved (UTC)  %2")
                                 : tr("Latest sample alert (ET)  %1     •     Sample loaded (UTC)  %2"))
                             .arg(latest, read_at));
    loading_ = false;
    update_controls();
}

void OptionsFlowScreen::accept_analytics(const quantdata::AnalyticsPage& page) {
    if (!page.error.isEmpty()) {
        show_failure(page.error);
        return;
    }
    chart_->show_page(chart_kind(), page);
    observed_ = page.as_of;
    received_ = QDateTime::currentDateTimeUtc();
    source_failed_ = false;
    update_provenance();
    const QString expiry =
        page.expiration.isValid() ? tr("Expiry %1").arg(page.expiration.toString(Qt::ISODate)) : tr("All expirations");
    const QString source = live() ? tr("Unusual Whales") : tr("Fictional sample");
    status_->setText(tr("%1   ·   %2   ·   Session %3 ET   ·   %4")
                         .arg(source, page.ticker, page.session_date.toString(Qt::ISODate), expiry));
    static const QTimeZone eastern("America/New_York");
    const QString as_of = page.as_of.isValid()
                              ? page.as_of.toTimeZone(eastern).toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"))
                              : tr("unreported");
    const QString loaded = QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    timestamps_->setText((chart_kind() == quantdata::AnalyticsKind::Gamma
                              ? tr("Latest strike recalculation (ET) %1   ·   Loaded (UTC) %2")
                              : tr("Last reported minute (ET) %1   ·   Loaded (UTC) %2"))
                             .arg(as_of, loaded));
    loading_ = false;
    update_controls();
}

void OptionsFlowScreen::update_provenance() {
    using namespace core::market;
    const auto now = QDateTime::currentDateTimeUtc();
    const auto* venue = venue_by_code("NYSE");
    const QString current = venue ? session_state_key(session_status(*venue, now).state) : tr("Unknown");
    const QString state = !live()                ? QStringLiteral("SAMPLE")
                          : source_failed_       ? QStringLiteral("STALE")
                          : !received_.isValid() ? QStringLiteral("UNVERIFIED")
                                                 : marketdesk::freshness(false, observed_, now, stream_clock_);
    auto time = [](const QDateTime& t) { return t.isValid() ? t.toUTC().toString(Qt::ISODate) : tr("unreported"); };
    provenance_->setText(tr("%1 · %2 · Last observation %3 · Receipt %4 · US equity session now %5")
                             .arg(state, live() ? tr("Unusual Whales") : tr("Local training fixture"), time(observed_),
                                  time(received_), current));
}

void OptionsFlowScreen::show_failure(const QString& message) {
    source_failed_ = true;
    update_provenance();
    loading_ = false;
    automatic_->setChecked(false);
    if (chart_view()) {
        chart_->show_message(message);
        status_->setText(live() ? tr("Unusual Whales · Chart unavailable") : tr("Sample data · Chart unavailable"));
    } else {
        status_->setText((live() ? tr("Unusual Whales request failed · %1") : tr("Sample data · %1")).arg(message));
    }
    update_controls();
}

void OptionsFlowScreen::show_selection() {
    const int row = table_->currentRow();
    if (row < 0 || row >= trades_.size() || table_->selectedItems().isEmpty()) {
        details_->clear();
        return;
    }
    const auto& t = trades_[row];
    const auto flag = [](std::optional<bool> value) {
        return !value ? tr("Unreported") : *value ? tr("Yes") : tr("No");
    };
    details_->setText(tr("%1 %2   ·   Trades in alert %3   ·   Ask-side premium %4   ·   Bid-side premium %5")
                          .arg(flow_text(t.ticker), flow_text(t.contract_type), flow_count(t.trade_count),
                               flow_dollars(t.ask_premium), flow_dollars(t.bid_premium)) +
                      QLatin1Char('\n') +
                      tr("Underlying %1   ·   Volume %2   ·   Open interest %3")
                          .arg(flow_dollars(t.stock_price), flow_count(t.volume), flow_count(t.open_interest)) +
                      QLatin1Char('\n') +
                      tr("Sweep %1   ·   Floor %2   ·   Multi-leg %3   ·   All opening %4")
                          .arg(flag(t.has_sweep), flag(t.has_floor), flag(t.has_multileg), flag(t.all_opening)));
}

void OptionsFlowScreen::update_controls() {
    const bool network = live();
    key_->setVisible(network);
    const bool standalone = views_->currentIndex() >= ExplorerView;
    automatic_->setVisible(network && has_key_ && !standalone);
    refresh_->setVisible(!standalone);
    refresh_->setEnabled(!loading_ && (!network || has_key_));
    more_->setEnabled(!loading_ && !cursor_.isEmpty());
    refresh_->setProperty("fincept_agent_risk", network ? QStringLiteral("spend") : QString());
    more_->setProperty("fincept_agent_risk", network ? QStringLiteral("spend") : QString());
    if (chart_view()) {
        automatic_->setToolTip(
            tr("Request updated chart data every 30 seconds while visible. Provider usage applies."));
        refresh_->setToolTip(network ? tr("Request chart data from your Unusual Whales account.")
                                     : tr("Reload the fictional chart."));
        return;
    }
    automatic_->setToolTip(
        tr("Request the first page every 30 seconds while this screen is visible. Provider usage applies."));
    refresh_->setToolTip(network ? tr("Request the first page from your Unusual Whales account.")
                                 : tr("Reload the fictional flow alerts."));
}

void OptionsFlowScreen::manage_key() {
    automatic_->setChecked(false);
    explorer_->cancel();
    stream_->stop();
    account_->cancel();
    indicators_->cancel();
    connections_->cancel();
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Unusual Whales API token"));
    auto* layout = new QVBoxLayout(&dialog);
    auto* explanation = new QLabel(has_key_ ? tr("An Unusual Whales token is saved. Enter a new token to replace it.")
                                            : tr("Enter the token from your Unusual Whales API subscription. Velo "
                                                 "stores it in this profile’s secure credential store."),
                                   &dialog);
    explanation->setWordWrap(true);
    dialog.setMinimumWidth(380);
    layout->addWidget(explanation);
    auto* input = new QLineEdit(&dialog);
    input->setAccessibleName(tr("Unusual Whales API token"));
    input->setEchoMode(QLineEdit::Password);
    layout->addWidget(input);
    auto* error = new QLabel(&dialog);
    error->setTextFormat(Qt::PlainText);
    error->setWordWrap(true);
    layout->addWidget(error);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
    auto* save = buttons->button(QDialogButtonBox::Save);
    save->setProperty("fincept_agent_risk", QStringLiteral("account"));
    save->setEnabled(false);
    connect(input, &QLineEdit::textChanged, &dialog,
            [save](const QString& text) { save->setEnabled(!text.trimmed().isEmpty()); });
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(save, &QPushButton::clicked, &dialog, [this, input, error, &dialog] {
        const auto result = client_->save_api_key(input->text().trimmed());
        if (result.is_err()) {
            error->setText(QString::fromStdString(result.error()));
            return;
        }
        input->clear();
        dialog.accept();
    });
    if (has_key_) {
        auto* remove = buttons->addButton(tr("Remove token"), QDialogButtonBox::DestructiveRole);
        remove->setProperty("fincept_agent_risk", QStringLiteral("account"));
        connect(remove, &QPushButton::clicked, &dialog, [this, error, &dialog] {
            const auto result = client_->remove_api_key();
            if (result.is_err()) {
                error->setText(QString::fromStdString(result.error()));
                return;
            }
            dialog.accept();
        });
    }
    layout->addWidget(buttons);
    if (dialog.exec() == QDialog::Accepted) {
        // A replacement token can belong to a different account even if both tokens are valid.
        explorer_->set_source(false, false);
        stream_->set_source(false, false);
        account_->set_source(false);
        indicators_->set_source(false, false);
        reset_view();
    }
}

} // namespace fincept::screens
