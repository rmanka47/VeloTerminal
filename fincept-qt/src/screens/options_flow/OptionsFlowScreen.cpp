#include "screens/options_flow/OptionsFlowScreen.h"

#include "screens/options_flow/OptionsFlowChart.h"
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

QString flow_text(const QString& value) {
    return value.isEmpty() ? QStringLiteral("—") : value;
}

QString flow_amount(const std::optional<double>& value) {
    return value ? QLocale().toString(*value, 'f', 2) : QStringLiteral("—");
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
    connect(client_, &services::QuantDataClient::response_received, this, [this](const QJsonObject& data) {
        if (loading_ && live() && !chart_view())
            accept_page(quantdata::parse_page(data));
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
    views_->addTab(tr("Trade Tape"));
    views_->addTab(tr("Price && Gamma"));
    views_->addTab(tr("Net Drift"));
    root->addWidget(views_);

    auto* actions = new QHBoxLayout;
    auto* source_caption = new QLabel(tr("Source"), this);
    source_ = new QComboBox(this);
    source_->setObjectName(QStringLiteral("flowSource"));
    source_->addItem(tr("Sample data"));
    source_->addItem(QStringLiteral("Quant Data"));
    source_caption->setBuddy(source_);
    actions->addWidget(source_caption);
    actions->addWidget(source_);
    key_ = new QPushButton(tr("API key…"), this);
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
    auto* expiry_controls = new QWidget(this);
    auto* expiry_layout = new QHBoxLayout(expiry_controls);
    expiry_layout->setContentsMargins(0, 0, 0, 0);
    exact_expiry_ = new QCheckBox(tr("Specific date"), expiry_controls);
    exact_expiry_->setObjectName(QStringLiteral("flowExactExpiry"));
    exact_expiry_->setToolTip(tr("Leave off to aggregate all expirations."));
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
    fields_ = {flow_field(tr("Session date (ET)"), session_, this), flow_field(tr("Ticker"), ticker_, this),
               flow_field(tr("Min. premium (USD)"), premium_, this), flow_field(tr("Expiration"), week_, this),
               flow_field(tr("Expiration filter"), expiry_controls, this)};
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
    table_->setAccessibleName(tr("Options trade prints"));
    table_->setHorizontalHeaderLabels({tr("Time (ET)"), tr("Ticker"), tr("Type"), tr("Strike ($)"), tr("Expiration"),
                                       tr("Contracts"), tr("Price ($)"), tr("Premium ($)"), tr("Side")});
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
    QWidget::hideEvent(event);
}

void OptionsFlowScreen::arrange_filters(bool narrow) {
    narrow_ = narrow;
    const bool analytics = chart_view();
    const int columns = narrow ? 2 : analytics ? 3 : 4;
    const QList<int> visible = analytics ? QList<int>{0, 1, 4} : QList<int>{0, 1, 2, 3};
    for (int i = 0; i < static_cast<int>(fields_.size()); ++i) {
        auto* field = fields_[static_cast<std::size_t>(i)];
        filters_->removeWidget(field);
        field->setVisible(visible.contains(i));
        filters_->setColumnStretch(i, i < columns ? 1 : 0);
    }
    for (int i = 0; i < visible.size(); ++i) {
        const int span = analytics && narrow && i == 2 ? 2 : 1;
        filters_->addWidget(fields_[static_cast<std::size_t>(visible[i])], i / columns, i % columns, 1, span);
    }
}

bool OptionsFlowScreen::chart_view() const {
    return views_->currentIndex() != 0;
}

quantdata::AnalyticsKind OptionsFlowScreen::chart_kind() const {
    return views_->currentIndex() == 1 ? quantdata::AnalyticsKind::Gamma : quantdata::AnalyticsKind::Drift;
}

quantdata::AnalyticsQuery OptionsFlowScreen::chart_query() const {
    const auto ticker = ticker_->text().trimmed().toUpper();
    return {ticker.isEmpty() ? QStringLiteral("SPY") : ticker, session_->date(),
            exact_expiry_->isChecked() ? expiration_->date() : QDate{}};
}

void OptionsFlowScreen::switch_view() {
    const bool analytics = chart_view();
    contents_->setCurrentWidget(analytics ? static_cast<QWidget*>(chart_) : static_cast<QWidget*>(table_));
    ticker_->setPlaceholderText(analytics ? tr("SPY (default)") : tr("All tickers"));
    more_->setVisible(!analytics);
    details_->setVisible(!analytics);
    arrange_filters(narrow_);
    reset_view();
}

bool OptionsFlowScreen::live() const {
    return source_->currentIndex() == 1;
}

quantdata::FlowQuery OptionsFlowScreen::query() const {
    return {session_->date(), ticker_->text().trimmed().toUpper(), premium_->value(), week_->isChecked()};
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
    if (!live()) {
        request_page(false);
        return;
    }
    const auto stored = client_->has_api_key();
    has_key_ = stored.is_ok() && stored.value();
    if (chart_view()) {
        status_->setText(tr("Quant Data · %1").arg(chart_query().ticker));
        if (stored.is_err())
            chart_->show_message(QString::fromStdString(stored.error()));
        else if (!has_key_)
            chart_->show_message(tr("Add your Quant Data API key to load this chart."));
        else
            chart_->show_message(tr("Refresh to request a chart for these filters."));
    } else if (stored.is_err()) {
        status_->setText(QString::fromStdString(stored.error()));
    } else {
        status_->setText(has_key_ ? tr("Quant Data · Refresh to request trades for these filters.")
                                  : tr("Quant Data · Add your provider API key to request trades."));
    }
    update_controls();
}

void OptionsFlowScreen::request_page(bool append) {
    if (loading_ || (append && cursor_.isEmpty()) || (live() && !has_key_))
        return;
    append_ = append;
    if (append)
        automatic_->setChecked(false);
    else if (automatic_->isChecked())
        timer_->start();
    if (!append) {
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
        status_->setText(tr("Quant Data · %1").arg(request.ticker));
        chart_->show_message(tr("Loading chart data…"));
        client_->fetch_analytics(kind, request);
        return;
    }
    if (!live()) {
        accept_page(quantdata::sample_page(query(), cursor_));
        return;
    }
    status_->setText(append ? tr("Quant Data · Loading more trades…") : tr("Quant Data · Requesting trades…"));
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
        if (!trade.id.isEmpty()) {
            if (displayed_ids_.contains(trade.id))
                continue;
            displayed_ids_.insert(trade.id);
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
                                 flow_amount(t.strike),
                                 flow_text(t.expiration.toString(Qt::ISODate)),
                                 flow_count(t.size),
                                 flow_amount(t.option_price),
                                 flow_amount(t.premium),
                                 flow_text(t.side)};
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
        count = tr("No matching trades");
    else if (trades_.size() == 1)
        count = tr("1 trade loaded");
    else
        count = tr("%1 trades loaded").arg(QLocale().toString(trades_.size()));
    status_->setText(live() ? tr("Quant Data · %1").arg(count) : tr("Simulated sample · %1").arg(count));
    const QString latest =
        latest_trade_.isValid() ? latest_trade_.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")) : QStringLiteral("—");
    const QString read_at = QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    timestamps_->setText((live() ? tr("Latest trade (ET)  %1     •     Retrieved (UTC)  %2")
                                 : tr("Latest sample trade (ET)  %1     •     Sample loaded (UTC)  %2"))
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
    const QString expiry =
        page.expiration.isValid() ? tr("Expiry %1").arg(page.expiration.toString(Qt::ISODate)) : tr("All expirations");
    const QString source = live() ? tr("Quant Data") : tr("Fictional sample");
    status_->setText(tr("%1   ·   %2   ·   Session %3 ET   ·   %4")
                         .arg(source, page.ticker, page.session_date.toString(Qt::ISODate), expiry));
    static const QTimeZone eastern("America/New_York");
    const QString as_of = page.as_of.isValid()
                              ? page.as_of.toTimeZone(eastern).toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"))
                              : tr("unreported");
    const QString quote_as_of =
        page.quote_time.isValid() ? page.quote_time.toTimeZone(eastern).toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"))
                                  : tr("unreported");
    timestamps_->setText(
        tr("Data as of (ET) %1   ·   Quote as of (ET) %2   ·   Loaded (UTC) %3")
            .arg(as_of, quote_as_of, QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"))));
    loading_ = false;
    update_controls();
}

void OptionsFlowScreen::show_failure(const QString& message) {
    loading_ = false;
    automatic_->setChecked(false);
    if (chart_view()) {
        chart_->show_message(message);
        status_->setText(live() ? tr("Quant Data · Chart unavailable") : tr("Sample data · Chart unavailable"));
    } else {
        status_->setText((live() ? tr("Quant Data request failed · %1") : tr("Sample data · %1")).arg(message));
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
    const QString unusual = t.is_unusual ? (*t.is_unusual ? tr("Yes") : tr("No")) : QStringLiteral("—");
    const QString underlying = t.stock_price ? QStringLiteral("$") + flow_amount(t.stock_price) : QStringLiteral("—");
    details_->setText(tr("%1 %2   ·   Underlying %3   ·   Volume %4   ·   Open interest %5")
                          .arg(flow_text(t.ticker), flow_text(t.contract_type), underlying, flow_count(t.volume),
                               flow_count(t.open_interest)) +
                      QLatin1Char('\n') +
                      tr("Consolidation %1   ·   Sentiment %2   ·   Unusual %3   ·   Trade ID %4")
                          .arg(flow_text(t.consolidation), flow_text(t.sentiment), unusual, flow_text(t.id)));
}

void OptionsFlowScreen::update_controls() {
    const bool network = live();
    key_->setVisible(network);
    automatic_->setVisible(network && has_key_);
    refresh_->setEnabled(!loading_ && (!network || has_key_));
    more_->setEnabled(!loading_ && !cursor_.isEmpty());
    refresh_->setProperty("fincept_agent_risk", network ? QStringLiteral("spend") : QString());
    more_->setProperty("fincept_agent_risk", network ? QStringLiteral("spend") : QString());
    if (chart_view()) {
        automatic_->setToolTip(
            tr("Request updated chart data every 30 seconds while visible. Provider usage applies."));
        refresh_->setToolTip(network ? tr("Request chart data from your Quant Data account.")
                                     : tr("Reload the fictional chart."));
        return;
    }
    automatic_->setToolTip(
        tr("Request the first page every 30 seconds while this screen is visible. Provider usage applies."));
    refresh_->setToolTip(network ? tr("Request the first page from your Quant Data account.")
                                 : tr("Reload the local sample trades."));
}

void OptionsFlowScreen::manage_key() {
    automatic_->setChecked(false);
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Quant Data API key"));
    auto* layout = new QVBoxLayout(&dialog);
    auto* explanation = new QLabel(has_key_ ? tr("A key is saved. Enter a new key to replace it.")
                                            : tr("Enter the API key for your Quant Data account."),
                                   &dialog);
    layout->addWidget(explanation);
    auto* input = new QLineEdit(&dialog);
    input->setAccessibleName(tr("Quant Data API key"));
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
        auto* remove = buttons->addButton(tr("Remove key"), QDialogButtonBox::DestructiveRole);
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
    if (dialog.exec() == QDialog::Accepted)
        reset_view();
}

} // namespace fincept::screens
