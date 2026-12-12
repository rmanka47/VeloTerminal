#include "core/events/EventBus.h"
#include "screens/investment_desk/DeskWidgets.h"
#include "screens/investment_desk/InvestmentDeskScreen.h"
#include "trading/AccountManager.h"
#include "trading/ActionCenter.h"
#include "ui/theme/Theme.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDoubleSpinBox>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTabWidget>
#include <QUuid>

namespace fincept::screens {
namespace {
QString measures(const QJsonObject& data, const QStringList& keys) {
    QStringList fields;
    for (const auto& k : keys) {
        auto name = k;
        fields << name.replace('_', ' ') + " " + desk::display(data.value(k));
    }
    return fields.join(QStringLiteral("  ·  "));
}
bool confirm_desk(QWidget* owner, const QString& title, const QString& text, bool live) {
    QMessageBox dialog(QMessageBox::Question, title, text, QMessageBox::Yes | QMessageBox::No, owner);
    dialog.setObjectName("deskConfirmation");
    dialog.setTextFormat(Qt::PlainText);
    dialog.setDefaultButton(QMessageBox::No);
    dialog.setEscapeButton(QMessageBox::No);
    if (live) {
        dialog.setProperty("fincept_agent_risk", QStringLiteral("order"));
        dialog.button(QMessageBox::Yes)->setProperty("fincept_agent_risk", QStringLiteral("order"));
    }
    return dialog.exec() == QMessageBox::Yes;
}
QDoubleSpinBox* usd(QWidget* p, const char* id, double value, double maximum) {
    auto* box = new QDoubleSpinBox(p);
    box->setObjectName(id);
    box->setDecimals(2);
    box->setRange(0.01, maximum);
    box->setValue(value);
    box->setPrefix("$");
    box->setKeyboardTracking(false);
    return box;
}
} // namespace

QWidget* InvestmentDeskScreen::order_page() {
    auto* p = new QWidget;
    auto* layout = new QVBoxLayout(p);
    auto* account_row = desk::toolbar(layout);
    mode_ = new QComboBox(p);
    mode_->setObjectName("deskMode");
    mode_->setAccessibleName(tr("Order environment"));
    mode_->addItem(tr("PAPER · local test broker"), "PAPER");
    mode_->addItem(tr("LIVE · real brokerage"), "LIVE");
    account_row->addWidget(mode_);
    mode_->setProperty("fincept_agent_risk", "account");
    broker_accounts_ = new QComboBox(p);
    broker_accounts_->setObjectName("deskBroker");
    broker_accounts_->setAccessibleName(tr("Live broker account"));
    account_row->addWidget(broker_accounts_);
    auto* setup = desk::button(tr("Broker accounts…"), "deskBrokerSetup", p);
    setup->setProperty("fincept_agent_risk", QStringLiteral("account"));
    account_row->addWidget(setup);
    connect(setup, &QPushButton::clicked, this, [] {
        EventBus::instance().publish("nav.switch_screen", {{"screen_id", QStringLiteral("equity_trading")},
                                                           {"section", QStringLiteral("accounts")}});
    });
    reconcile_ = desk::button(tr("Reconcile account"), "deskReconcile", p);
    account_row->addWidget(reconcile_);
    arm_ = new QCheckBox(tr("Arm LIVE orders for this session"), p);
    arm_->setObjectName("deskArm");
    arm_->setProperty("fincept_agent_risk", QStringLiteral("order"));
    account_row->addWidget(arm_);
    stop_ = desk::button(tr("Stop new orders"), "deskStop", p);
    stop_->setProperty("fincept_agent_risk", "order");
    account_row->addWidget(stop_);
    connect(stop_, &QPushButton::clicked, this, [this] {
        disarm();
        update_controls();
        request("exec_limits", {{"disable_new", true}});
    });
    account_state_ = desk::label(tr("PAPER · Local fixture. Reconcile the account to verify the paper ledger."), p,
                                 "deskAccountState");
    layout->addWidget(account_state_);
    auto* ticket = desk::toolbar(layout);
    ticket->addWidget(desk::label(tr("Instrument"), p));
    symbol_ = new QComboBox(p);
    symbol_->setObjectName("deskSymbol");
    symbol_->setEditable(true);
    symbol_->setInsertPolicy(QComboBox::NoInsert);
    symbol_->lineEdit()->setMaxLength(40);
    symbol_->setAccessibleName(tr("Stock ticker or OCC option identifier"));
    symbol_->addItems({"SPY", "BWXT", "GEV", "OKLO", "SMR", "SPY270115C00600000"});
    ticket->addWidget(symbol_);
    quote_ = desk::button(tr("Refresh quote"), "deskQuote", p);
    ticket->addWidget(quote_);
    side_ = new QComboBox(p);
    side_->setObjectName("deskSide");
    side_->addItems({"BUY", "SELL"});
    ticket->addWidget(side_);
    ticket->addWidget(desk::label(tr("Quantity"), p));
    quantity_ = new QSpinBox(p);
    quantity_->setObjectName("deskQuantity");
    quantity_->setRange(1, 1000000);
    ticket->addWidget(quantity_);
    ticket->addWidget(desk::label(tr("Limit / unit"), p));
    limit_ = usd(p, "deskLimit", 0, 10000000);
    limit_->setMinimum(0);
    limit_->setValue(0);
    limit_->setSpecialValueText(tr("Enter limit"));
    ticket->addWidget(limit_);
    preview_order_ = desk::button(tr("Preview limit order"), "deskPreview", p);
    ticket->addWidget(preview_order_);
    quote_state_ = desk::label(tr("Request the instrument’s bid, ask and available size."), p, "deskQuoteState");
    layout->addWidget(quote_state_);
    preview_state_ =
        desk::label(tr("A preview shows the multiplier, estimated fees, buying power and defined maximum loss."), p,
                    "deskPreviewState");
    layout->addWidget(preview_state_);
    reveal_power_ = new QCheckBox(tr("Show account buying power for this preview"), p);
    reveal_power_->setObjectName("deskRevealPower");
    reveal_power_->setProperty("fincept_agent_risk", QStringLiteral("account"));
    layout->addWidget(reveal_power_);
    connect(reveal_power_, &QCheckBox::toggled, this, [this] { display_preview(); });
    auto* controls = desk::toolbar(layout);
    submit_ = desk::button(tr("Confirm and submit…"), "deskSubmit", p);
    controls->addWidget(submit_);
    cancel_ = desk::button(tr("Cancel selected…"), "deskCancel", p);
    controls->addWidget(cancel_);
    replace_ = desk::button(tr("Preview replacement"), "deskReplace", p);
    controls->addWidget(replace_);
    advance_ = desk::button(tr("Advance paper market"), "deskAdvance", p);
    controls->addWidget(advance_);
    reject_ = desk::button(tr("Paper rejection"), "deskReject", p);
    controls->addWidget(reject_);
    connect(reject_, &QPushButton::clicked, this, [this] {
        if (mode() == "PAPER" && !selected_order().isEmpty())
            request("exec_advance", {{"order_id", selected_order()}, {"fixture_response", "REJECT"}});
    });
    auto* review = desk::button(tr("Review selected order"), "deskReview", p);
    controls->addWidget(review);
    order_tabs_ = new QTabWidget(p);
    order_tabs_->setObjectName("deskOrderTabs");
    order_tabs_->setUsesScrollButtons(true);
    auto add = [&](const QString& name, const char* id) {
        auto* t = desk::table(id, p);
        order_tabs_->addTab(t, name);
        return t;
    };
    orders_ = add(tr("Orders"), "deskOrders");
    fills_ = add(tr("Fills and costs"), "deskFills");
    positions_ = add(tr("Positions and Greeks"), "deskPositions");
    audit_ = add(tr("Audit"), "deskAudit");
    payoff_page_ = new QWidget(p);
    auto* scenario_layout = new QVBoxLayout(payoff_page_);
    payoff_details_ = desk::label(tr("Preview a long option or equity limit to compare outcomes."), payoff_page_);
    scenario_layout->addWidget(payoff_details_);
    payoff_ = desk::table("deskPayoff", payoff_page_);
    scenario_layout->addWidget(payoff_, 1);
    order_tabs_->addTab(payoff_page_, tr("Payoff review"));
    auto* risk = new QWidget(p);
    auto* settings = new QVBoxLayout(risk);
    settings->addWidget(
        desk::label(tr("Single-leg limit orders. A contract’s multiplier applies to its option premium. Short or "
                       "multi-leg positions require separate support. Unavailable marks or Greeks stay blank. Theta is "
                       "time decay, and vega measures sensitivity to a change in implied volatility."),
                    risk));
    auto* thresholds = desk::toolbar(settings);
    thresholds->addWidget(desk::label(tr("Max units"), risk));
    max_quantity_ = new QSpinBox(risk);
    max_quantity_->setObjectName("deskMaxQuantity");
    max_quantity_->setRange(1, 1000000);
    thresholds->addWidget(max_quantity_);
    thresholds->addWidget(desk::label(tr("Max order value"), risk));
    max_notional_ = usd(risk, "deskMaxNotional", 2500, 100000000);
    thresholds->addWidget(max_notional_);
    thresholds->addWidget(desk::label(tr("Max defined loss"), risk));
    max_loss_ = usd(risk, "deskMaxLoss", 2500, 100000000);
    thresholds->addWidget(max_loss_);
    disable_ = new QCheckBox(tr("Disable new orders; allow cancellation"), risk);
    disable_->setObjectName("deskDisable");
    thresholds->addWidget(disable_);
    save_limits_ = desk::button(tr("Apply limits"), "deskSaveLimits", risk);
    thresholds->addWidget(save_limits_);
    settings->addStretch();
    order_tabs_->addTab(risk, tr("Risk limits"));
    layout->addWidget(order_tabs_, 1);
    position_details_ = desk::label({}, p, "deskPositionDetails");
    position_details_->hide();
    layout->addWidget(position_details_);
    connect(order_tabs_, &QTabWidget::currentChanged, this, [this] { describe_position(); });
    connect(positions_, &QTableWidget::itemSelectionChanged, this, &InvestmentDeskScreen::describe_position);

    connect(mode_, &QComboBox::currentIndexChanged, this, [this] { change_scope(); });
    connect(broker_accounts_, &QComboBox::currentIndexChanged, this, [this] {
        if (mode() == "LIVE")
            change_scope();
    });
    connect(arm_, &QCheckBox::toggled, this, [this](bool on) {
        clear_ticket();
        if (on && (!reconciled_ || mode() != "LIVE" ||
                   !confirm_desk(this, tr("Arm real-money orders"),
                                 tr("Enable single-leg limit orders for this LIVE broker session? Each submission will "
                                    "require a separate confirmation."),
                                 true))) {
            QSignalBlocker b(arm_);
            arm_->setChecked(false);
        }
        update_controls();
    });
    connect(symbol_, &QComboBox::currentTextChanged, this, [this] {
        clear_ticket();
        reviewed_quote_ = false;
        reviewed_market_ = {};
        limit_->setValue(0);
        quantity_->setValue(1);
        side_->setCurrentIndex(0);
        quote_state_->setText(tr("Request a quote for this instrument."));
        update_controls();
    });
    connect(side_, &QComboBox::currentIndexChanged, this, [this] { clear_ticket(); });
    connect(quantity_, &QSpinBox::valueChanged, this, [this] { clear_ticket(); });
    connect(limit_, &QDoubleSpinBox::valueChanged, this, [this] {
        clear_ticket();
        update_controls();
    });
    connect(orders_, &QTableWidget::itemSelectionChanged, this, [this] { update_controls(); });
    connect(reconcile_, &QPushButton::clicked, this, [this] {
        disarm();
        request("exec_reconcile");
    });
    connect(quote_, &QPushButton::clicked, this, [this] {
        clear_ticket();
        reviewed_quote_ = false;
        request("exec_quote", {{"symbol", symbol_->currentText().trimmed().toUpper()}});
    });
    connect(preview_order_, &QPushButton::clicked, this, [this] { prepare_order(false); });
    connect(replace_, &QPushButton::clicked, this, [this] { prepare_order(true); });
    connect(cancel_, &QPushButton::clicked, this, &InvestmentDeskScreen::cancel_order);
    connect(submit_, &QPushButton::clicked, this, &InvestmentDeskScreen::submit_order);
    connect(advance_, &QPushButton::clicked, this, [this] {
        if (mode() != "PAPER" || selected_order().isEmpty())
            return;
        request("exec_advance", {{"order_id", selected_order()}});
    });
    connect(review, &QPushButton::clicked, this, [this] {
        const auto order = selected_order();
        if (order.isEmpty())
            return;
        journal_["preferred_order"] = order;
        pages_->setCurrentIndex(2);
    });
    connect(save_limits_, &QPushButton::clicked, this, [this] {
        if (mode() == "LIVE" &&
            !confirm_desk(
                this, tr("Confirm risk settings"),
                tr("Change the selected LIVE account’s risk limits and order switch? This clears any current preview."),
                true))
            return;
        disarm();
        request("exec_limits", {{"max_quantity", max_quantity_->value()},
                                {"max_notional", max_notional_->value()},
                                {"max_loss", max_loss_->value()},
                                {"disable_new", disable_->isChecked()}});
    });
    return p;
}

void InvestmentDeskScreen::refresh_accounts() {
    const auto current = scope_id();
    const QSignalBlocker block(broker_accounts_);
    broker_accounts_->clear();
    broker_accounts_->addItem(tr("Select live Alpaca account"), QString{});
    int n = 0;
    for (const auto& account : trading::AccountManager::instance().active_accounts()) {
        if (account.broker_id == "alpaca" && account.trading_mode == "live") {
            const auto label = account.display_name.isEmpty() ? tr("Alpaca LIVE %1").arg(++n) : account.display_name;
            broker_accounts_->addItem(label, account.account_id);
        }
    }
    const auto i = broker_accounts_->findData(current);
    broker_accounts_->setCurrentIndex(i < 0 ? 0 : i);
    broker_accounts_->setVisible(mode() == "LIVE");
    arm_->setVisible(mode() == "LIVE");
    advance_->setVisible(mode() == "PAPER");
}

void InvestmentDeskScreen::change_scope() {
    if (changing_scope_)
        return;
    changing_scope_ = true;
    ++context_generation_;
    disarm();
    // A ticket from a different account is never a default for a new order.
    symbol_->clear();
    if (mode() == "PAPER")
        symbol_->addItems({"SPY", "BWXT", "GEV", "OKLO", "SMR", "SPY270115C00600000"});
    else
        symbol_->lineEdit()->setPlaceholderText(tr("Ticker or OCC"));
    quantity_->setValue(1);
    limit_->setValue(0);
    side_->setCurrentIndex(0);
    session_id_ = QUuid::createUuid().toString(QUuid::WithoutBraces);
    reviewed_quote_ = false;
    account_ = {};
    const auto order = journal_["order"].toObject()["order_id"].toString();
    if (review_dirty_ && !order.isEmpty())
        review_drafts_[order] = QJsonObject{
            {"entry_reason", entry_->toPlainText()}, {"invalidation", invalidation_->toPlainText()},
            {"lesson", lesson_->toPlainText()},      {"planned_risk", planned_->text()},
            {"actual_risk", actual_->text()},        {"revision", journal_["review"].toObject()["revision"].toInt()}};
    journal_ = {};
    reveal_power_->setChecked(false);
    include_notes_->setChecked(false);
    journal_order_->clear();
    entry_->clear();
    invalidation_->clear();
    lesson_->clear();
    planned_->clear();
    actual_->clear();
    review_dirty_ = false;
    for (QWidget* w : QList<QWidget*>{entry_, invalidation_, planned_, actual_, lesson_, save_review_, export_review_})
        w->setEnabled(false);
    desk::fill(review_fills_, {}, {});
    journal_evidence_->setText(mode() + " · " + tr("No ledger loaded for this account."));
    quote_state_->setText(tr("Request a quote for this account and instrument."));
    account_state_->setText(mode() == "LIVE" ? tr("LIVE · No verified reconciliation for this session.")
                                             : tr("PAPER · Local fixture."));
    desk::fill(orders_, {}, {});
    desk::fill(fills_, {}, {});
    desk::fill(positions_, {}, {});
    desk::fill(audit_, {}, {});
    refresh_accounts();
    changing_scope_ = false;
    update_controls();
    if (pages_->currentIndex() == 1 || pages_->currentIndex() == 2)
        refresh_page();
}

bool InvestmentDeskScreen::live_broker(QJsonObject& args, QString& message) const {
    auto& manager = trading::AccountManager::instance();
    const auto id = scope_id();
    const auto account = manager.get_account(id);
    if (id.isEmpty() || account.account_id != id || !account.is_active || account.broker_id != "alpaca" ||
        account.trading_mode != "live" || manager.connection_state(id) != trading::ConnectionState::Connected) {
        message = tr("Select a connected LIVE Alpaca account in Broker accounts.");
        return false;
    }
    QString error;
    const auto credentials = manager.load_credentials(id, &error);
    if (!error.isEmpty() || credentials.additional_data.toLower() != "live" || !credentials.api_key.startsWith("AK") ||
        credentials.api_secret.isEmpty()) {
        message = tr("Velo could not verify the connected account’s live credentials. Open Broker accounts.");
        return false;
    }
    args["_broker"] =
        QJsonObject{{"account_id", id},  {"broker", "alpaca"},         {"environment", "live"},
                    {"connected", true}, {"key", credentials.api_key}, {"secret", credentials.api_secret}};
    return true;
}

void InvestmentDeskScreen::disarm() {
    revoke_approval();
    reconciled_ = false;
    reviewed_quote_ = false;
    reviewed_market_ = {};
    quote_state_->setText(tr("Request a new quote for this instrument."));
    {
        QSignalBlocker blocked(arm_);
        arm_->setChecked(false);
    }
    clear_ticket();
}
void InvestmentDeskScreen::clear_ticket() {
    preview_ = {};
    preview_state_->setText(tr("Preview the current ticket to inspect its risk and costs."));
    submit_->setEnabled(false);
    payoff_->setRowCount(0);
    payoff_details_->setText(tr("Preview a long option or equity limit to compare outcomes."));
    if (order_tabs_->currentWidget() == payoff_page_)
        order_tabs_->setCurrentWidget(orders_);
}
QString InvestmentDeskScreen::selected_order() const {
    const auto* item = orders_->item(orders_->currentRow(), 0);
    return item ? item->data(Qt::UserRole).toJsonObject()["order_id"].toString() : QString{};
}

void InvestmentDeskScreen::update_controls() {
    const bool live = mode() == "LIVE";
    for (QWidget* w : QList<QWidget*>{submit_, cancel_, replace_, disable_, save_limits_, preview_order_})
        w->setProperty("fincept_agent_risk", live ? QStringLiteral("order") : QString());
    for (QWidget* w : QList<QWidget*>{broker_accounts_, reconcile_})
        w->setProperty("fincept_agent_risk", live ? QStringLiteral("account") : QString());
    const bool selected = !live || !scope_id().isEmpty();
    const bool allowed =
        !account_["disable_new"].toBool() && (!live || !trading::ActionCenter::instance().kill_switch_running());
    const bool ready = selected && reconciled_ && allowed && (!live || arm_->isChecked());
    arm_->setEnabled(live && reconciled_ && allowed);
    stop_->setEnabled(selected && !account_["disable_new"].toBool());
    reject_->setVisible(!live);
    reconcile_->setEnabled(selected);
    quote_->setEnabled(selected && !symbol_->currentText().trimmed().isEmpty());
    save_limits_->setEnabled(selected);
    preview_order_->setEnabled(ready && reviewed_quote_ && limit_->value() > 0);
    submit_->setEnabled(ready && !preview_.isEmpty());
    auto item = orders_->item(orders_->currentRow(), 0);
    const auto status = item ? item->data(Qt::UserRole).toJsonObject()["status"].toString().toUpper() : QString{};
    const bool open =
        !selected_order().isEmpty() &&
        !QStringList{"FILLED", "CANCELED", "CANCELLED", "REJECTED", "REPLACED", "EXPIRED"}.contains(status);
    cancel_->setEnabled(selected && open);
    replace_->setEnabled(ready && open && reviewed_quote_ && limit_->value() > 0);
    reject_->setEnabled(!live && selected && open && status == "ACCEPTED");
    advance_->setEnabled(!live && selected && open);
    advance_->setVisible(!live);
}

void InvestmentDeskScreen::prepare_order(bool replace) {
    clear_ticket();
    QJsonObject args{{"symbol", symbol_->currentText().trimmed().toUpper()},
                     {"side", side_->currentText()},
                     {"quantity", quantity_->value()},
                     {"limit_price", limit_->value()}};
    if (replace) {
        const auto id = selected_order();
        if (id.isEmpty())
            return;
        args["replace_order_id"] = id;
    }
    request("exec_preview", args);
}
void InvestmentDeskScreen::display_preview() {
    if (preview_.isEmpty())
        return;
    const auto usd_field = [this](const QString& key) { return QString::number(preview_[key].toDouble(), 'f', 2); };
    const auto size = preview_["displayed_size"].toInt();
    const auto qty = preview_["quantity"].toInt();
    const auto replace = preview_["replace_order_id"].isString();
    const auto& i = preview_["instrument"].toObject();
    const auto contract = i["asset"].toString() == "OPTION"
                              ? tr("%1 $%2 %3 · expiry %4")
                                    .arg(i["underlying"].toString(), desk::display(i["strike"]), i["right"].toString(),
                                         i["expiry"].toString())
                              : preview_["symbol"].toString();
    QString text =
        tr("%1  ·  %2  ·  %3  ·  %4 %5 × %6 at $%7 limit  ·  DAY\nValue $%8  ·  Entry or exit fees ~$%9  ·  "
           "Incremental risk $%10")
            .arg(mode(), replace ? tr("REPLACE") : preview_["position_effect"].toString(), contract,
                 preview_["side"].toString(), QString::number(qty), desk::display(preview_["multiplier"]),
                 usd_field("limit_price"), usd_field("notional"), usd_field("estimated_fees"), usd_field("max_loss"));
    if (reveal_power_->isChecked())
        text += tr("  ·  Usable buying power $%1").arg(usd_field("buying_power"));
    if (qty > size)
        text += tr("\nOnly %1 displayed at the opposite quote. Partial fills or no fill are possible.").arg(size);
    preview_state_->setText(text);
    QString detail = preview_["payoff_basis"].toString();
    if (preview_["break_even"].isDouble())
        detail = tr("Break-even $%1  ·  ").arg(desk::display(preview_["break_even"])) + detail;
    if (preview_["risk_basis"].isString())
        detail += "\n" + preview_["risk_basis"].toString();
    payoff_details_->setText(detail);
    desk::fill(payoff_, preview_["payoff"].toArray(),
               {"underlying_usd", "unit_value_usd", "lot_value_usd", "net_pl_usd", "outcome"});
    payoff_->setHorizontalHeaderLabels(
        {tr("Underlying ($)"), tr("Value per unit ($)"), tr("Position value ($)"), tr("Net P/L ($)"), tr("Outcome")});
    payoff_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    payoff_->clearSelection();
    for (int row = 0; row < payoff_->rowCount(); ++row) {
        auto* pl = payoff_->item(row, 3);
        const auto result = pl->text().toDouble();
        if (result != 0)
            pl->setForeground(QColor(result < 0 ? ui::colors::NEGATIVE() : ui::colors::POSITIVE()));
        for (int col = 2; col <= 3; ++col) {
            auto* cell = payoff_->item(row, col);
            cell->setText(QString::number(cell->text().toDouble(), 'f', 2));
        }
    }
}
void InvestmentDeskScreen::submit_order() {
    const auto signed_preview = preview_;
    const auto revision = context_generation_;
    if (signed_preview["preview_id"].toString().isEmpty())
        return;
    const auto text = (signed_preview["replace_order_id"].isString()
                           ? tr("%1 · %2\n%3\n\nReplace the selected order with these terms?")
                           : tr("%1 · %2\n%3\n\nSubmit this limit order?"))
                          .arg(mode(), signed_preview["symbol"].toString(),
                               measures(signed_preview, {"side", "quantity", "limit_price", "multiplier",
                                                         "estimated_fees", "max_loss"}));
    if (!confirm_desk(this, tr("Confirm %1 order").arg(mode()), text, mode() == "LIVE"))
        return;
    if (revision != context_generation_ || signed_preview != preview_)
        return;
    clear_ticket();
    request("exec_submit", {{"preview_id", signed_preview["preview_id"]}, {"confirmed", true}});
}
void InvestmentDeskScreen::cancel_order() {
    const auto id = selected_order();
    const auto revision = context_generation_;
    if (id.isEmpty() ||
        !confirm_desk(this, tr("Confirm cancellation"),
                      tr("Request cancellation of selected %1 order %2?").arg(mode(), id), mode() == "LIVE"))
        return;
    if (revision == context_generation_)
        request("exec_cancel", {{"order_id", id}, {"confirmed", true}});
}

void InvestmentDeskScreen::describe_position() {
    const bool visible = order_tabs_->currentWidget() == positions_;
    position_details_->setVisible(visible);
    if (!visible)
        return;
    auto* item = positions_->item(positions_->currentRow(), 0);
    if (!item) {
        position_details_->setText(tr("Select a position to review its price, volatility and time exposure."));
        return;
    }
    const auto row = item->data(Qt::UserRole).toJsonObject();
    const auto metric = [&](const QString& key) { return desk::display(row[key]); };
    const auto stamp = row["as_of"].isString()
                           ? tr("mark as of %1").arg(metric("as_of"))
                           : tr("mark time unknown · account received %1").arg(metric("received_at"));
    QString text = tr("%1   ·   %2   ·   %3   ·   %4   ·   %5\n")
                       .arg(metric("symbol"), mode(), metric("source"), metric("quality"), stamp);
    if (mode() == "PAPER")
        text += tr("Paper marks use the sample bid. Cost includes entry fees. ");
    else
        text += tr("Broker marks are indicative. Refresh an independent quote before trading. ");
    if (row["multiplier"].toInt() == 1) {
        text += tr("A $1 move changes the stock position by about $%1 before costs.").arg(metric("delta"));
    } else if (row["greeks_as_of"].isString() && row["delta"].isDouble() && row["gamma"].isDouble() &&
               row["theta"].isDouble() && row["vega"].isDouble()) {
        const auto delta = row["delta"].toDouble();
        const auto half_gamma = row["gamma"].toDouble() / 2;
        const auto dollars = [](double n) { return QString::number(n, 'f', 2); };
        text +=
            tr("Position Greeks at %1, scaled by units and multiplier.\n"
               "Delta %2 share equivalents. Gamma changes delta by %3 per $1. "
               "A $1 rise implies about $%4 and a $1 fall about $%5 using delta and half gamma.\n"
               "Theta $%6 per day. Vega $%7 per percentage point of IV. "
               "These local estimates hold other inputs fixed and exclude exit costs.")
                .arg(metric("greeks_as_of"), metric("delta"), metric("gamma"), dollars(delta + half_gamma),
                     dollars(-delta + half_gamma), dollars(row["theta"].toDouble()), dollars(row["vega"].toDouble()));
    } else {
        text += tr("Independently timestamped Greeks are unavailable. Missing exposure is unknown.");
    }
    position_details_->setText(text);
}

void InvestmentDeskScreen::update_freshness() {
    if (busy_ || !isVisible() || pages_->currentIndex() != 1)
        return;
    const bool live = mode() == "LIVE";
    const auto now = QDateTime::currentDateTimeUtc();
    const auto expired = [&](QJsonValue field, int seconds) {
        auto t = QDateTime::fromString(field.toString(), Qt::ISODateWithMs);
        return !t.isValid() || t.msecsTo(now) < -1000 || t.msecsTo(now) > seconds * 1000;
    };
    if (live && reconciled_ && expired(account_["received_at"], 90)) {
        disarm();
        account_state_->setText(tr("LIVE · STALE · Broker snapshot expired. Reconcile again before arming."));
        for (int i = 0; i < positions_->rowCount(); ++i)
            if (auto* cell = positions_->item(i, positions_->columnCount() - 2))
                cell->setText(tr("STALE"));
        describe_position();
        update_controls();
        return;
    }
    if (reviewed_quote_ && (expired(reviewed_market_["received_at"], live ? 15 : 120) ||
                            (live && expired(reviewed_market_["as_of"], 15)))) {
        reviewed_quote_ = false;
        clear_ticket();
        quote_state_->setText(
            tr("%1 · STALE · %2 · Last observation %3 · Refresh the quote.")
                .arg(mode(), reviewed_market_["source"].toString(), reviewed_market_["as_of"].toString()));
        update_controls();
    }
}

void InvestmentDeskScreen::accept_execution(const QString& action, const QJsonObject& data) {
    if (data["mode"].toString() != mode()) {
        disarm();
        status_->setText(tr("Account environment mismatch. Reconcile again."));
        return;
    }
    account_ = data;
    if (mode() == "PAPER" || action == "exec_reconcile")
        reconciled_ = data["reconciled"].toBool() && data["connected"].toBool();
    if (!data["reconciled"].toBool() || !data["connected"].toBool())
        disarm();
    account_state_->setText(tr("%1  ·  %2  ·  %3  ·  %4  ·  %5  ·  %6")
                                .arg(mode(), desk::display(data["quality"]), desk::display(data["source"]),
                                     desk::display(data["as_of"]), desk::display(data["session"]),
                                     data["disable_new"].toBool() ? tr("NEW ORDERS STOPPED")
                                     : reconciled_                ? tr("Reconciled")
                                                                  : tr("Reconciliation required")));
    const auto settings = data["limits"].toObject();
    if (!settings.isEmpty()) {
        max_quantity_->setValue(settings["max_quantity"].toInt());
        max_notional_->setValue(settings["max_notional"].toDouble());
        max_loss_->setValue(settings["max_loss"].toDouble());
        disable_->setChecked(data["disable_new"].toBool());
    }
    const auto last = selected_order();
    desk::fill(orders_, data["orders"].toArray(),
               {"order_id", "symbol", "side", "quantity", "limit_price", "status", "filled_quantity", "mode"});
    if (!last.isEmpty())
        for (int i = 0; i < orders_->rowCount(); ++i)
            if (orders_->item(i, 0)->text() == last) {
                orders_->selectRow(i);
                break;
            }
    desk::fill(fills_, data["fills"].toArray(), {"symbol", "side", "quantity", "price", "fee", "as_of", "order_id"});
    desk::fill(positions_, data["positions"].toArray(),
               {"symbol", "quantity", "avg_cost", "multiplier", "mark", "market_value", "unrealized_pnl",
                "realized_pnl", "delta", "gamma", "theta", "vega", "greeks_as_of", "source", "quality", "as_of"});
    desk::fill(audit_, data["audit"].toArray(), {"as_of", "action", "status", "reason", "order_id"});
    orders_->setColumnWidth(0, 306);
    orders_->setColumnWidth(1, 194);
    orders_->setColumnWidth(5, 182);
    fills_->setColumnWidth(0, 198);
    fills_->setColumnWidth(5, 240);
    fills_->setColumnWidth(6, 310);
    // Keep the P/L sign, Greeks and their units legible at a laptop width.
    const QStringList position_labels{tr("Symbol"),     tr("Qty"),       tr("Avg cost"),     tr("Mult."),
                                      tr("Mark"),       tr("Value ($)"), tr("Open P/L ($)"), tr("Realized ($)"),
                                      tr("Delta"),      tr("Gamma"),     tr("Theta"),        tr("Vega"),
                                      tr("Greeks UTC"), tr("Source"),    tr("Quality"),      tr("Mark UTC")};
    positions_->setHorizontalHeaderLabels(position_labels);
    const int widths[] = {200, 66, 104, 76, 90, 113, 126, 126, 93, 93, 93, 93, 245, 300, 190, 245};
    for (int col = 0; col < positions_->columnCount(); ++col)
        positions_->setColumnWidth(col, widths[col]);
    for (int row = 0; row < positions_->rowCount(); ++row) {
        for (int col = 1; col <= 11; ++col) {
            auto* cell = positions_->item(row, col);
            bool ok = false;
            const auto n = cell->text().toDouble(&ok);
            if (!ok)
                continue;
            cell->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            if (col >= 5 && col <= 7)
                cell->setText(QString::number(n, 'f', 2));
            if ((col == 6 || col == 7) && n != 0)
                cell->setForeground(QColor(n < 0 ? ui::colors::NEGATIVE() : ui::colors::POSITIVE()));
        }
    }
    describe_position();
    audit_->setColumnWidth(0, 244);
    audit_->setColumnWidth(2, 162);
    audit_->setColumnWidth(3, 544);
    audit_->setColumnWidth(4, 310);
    if (action == "exec_quote") {
        const auto q = data["quote"].toObject();
        reviewed_market_ = q;
        reviewed_quote_ = !q.isEmpty() && q["bid"].isDouble() && q["ask"].isDouble();
        quote_state_->setText(tr("%1    Bid $%2 × %3    Ask $%4 × %5     ·     %6  ·  %7  ·  %8  ·  %9")
                                  .arg(desk::display(q["symbol"]), QString::number(q["bid"].toDouble(), 'f', 2),
                                       desk::display(q["bid_size"]), QString::number(q["ask"].toDouble(), 'f', 2),
                                       desk::display(q["ask_size"]), desk::display(q["source"]),
                                       desk::display(q["quality"]), desk::display(q["as_of"]),
                                       desk::display(q["session"])));
    }
    if (action == "exec_preview") {
        preview_ = data["preview"].toObject();
        display_preview();
        order_tabs_->setCurrentWidget(payoff_page_);
    } else if (action != "exec_quote")
        clear_ticket();
    if (action == "exec_submit") {
        order_tabs_->setCurrentWidget(orders_);
        for (int i = 0; i < orders_->rowCount(); ++i)
            if (orders_->item(i, 0)->text() == data["order_id"].toString()) {
                orders_->selectRow(i);
                break;
            }
    }
    if (data["message"].isString())
        status_->setText(mode() + " · " + data["message"].toString().left(500));
    update_freshness();
    update_controls();
}
} // namespace fincept::screens
