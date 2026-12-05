#include "screens/options_flow/UnusualWhalesAccountPanel.h"

#include "services/quant_data/QuantDataClient.h"
#include "storage/secure/SecureStorage.h"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHideEvent>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QShowEvent>
#include <QTimer>
#include <QVBoxLayout>

namespace fincept::screens {
namespace {
using uwaccount::Action;
QString request_text(const uwaccount::Request& request) {
    QString text = QString::fromLatin1(request.method()) + QLatin1Char(' ') + request.url().toString();
    if (!request.body().isEmpty())
        text +=
            QStringLiteral("\n\n") + QString::fromUtf8(QJsonDocument(request.body()).toJson(QJsonDocument::Indented));
    return text;
}
} // namespace

UnusualWhalesAccountPanel::UnusualWhalesAccountPanel(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("uwAccountPanel"));
    client_ = new services::QuantDataClient(this);
    auto* outer = new QVBoxLayout(this);
    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    outer->addWidget(scroll);
    auto* page = new QWidget(scroll);
    auto* body = new QVBoxLayout(page);
    scroll->setWidget(page);
    inputs_ = new QWidget(page);
    form_ = new QFormLayout(inputs_);
    form_->setContentsMargins(0, 0, 0, 0);
    form_->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    body->addWidget(inputs_);

    action_ = new QComboBox(inputs_);
    action_->setObjectName(QStringLiteral("uwAccountAction"));
    auto add = [&](const QString& title, Action a) { action_->addItem(title, static_cast<int>(a)); };
    add(tr("Create stock watchlist"), Action::CreateStocks);
    add(tr("Add tickers to stock watchlist"), Action::AddTickers);
    add(tr("Remove tickers from stock watchlist"), Action::RemoveTickers);
    add(tr("Replace stock watchlist"), Action::ReplaceStocks);
    add(tr("Delete stock watchlist"), Action::DeleteStocks);
    add(tr("Create option watchlist"), Action::CreateOptions);
    add(tr("Replace option watchlist"), Action::ReplaceOptions);
    add(tr("Delete option watchlist"), Action::DeleteOptions);
    add(tr("Create or update custom alert"), Action::Alert);
    form_->addRow(tr("Account action"), action_);

    id_ = new QLineEdit(inputs_);
    id_->setObjectName(QStringLiteral("uwAccountId"));
    id_->setPlaceholderText(tr("UUID from the account's watchlists or alert configurations"));
    form_->addRow(tr("Existing ID"), id_);
    name_ = new QLineEdit(inputs_);
    name_->setObjectName(QStringLiteral("uwAccountName"));
    form_->addRow(tr("Name"), name_);
    symbols_ = new QPlainTextEdit(inputs_);
    symbols_->setObjectName(QStringLiteral("uwAccountSymbols"));
    symbols_->setMaximumHeight(65);
    form_->addRow(tr("Symbols"), symbols_);
    color_ = new QComboBox(inputs_);
    color_->setObjectName(QStringLiteral("uwAccountColor"));
    color_->addItem(tr("Provider default or existing color"), QString());
    for (const auto& color : uwaccount::colors())
        color_->addItem(color, color);
    form_->addRow(tr("Color"), color_);

    alert_type_ = new QComboBox(inputs_);
    alert_type_->setEditable(true);
    alert_type_->setObjectName(QStringLiteral("uwAccountAlertType"));
    alert_type_->addItems({"flow_alerts", "news", "chain_oi_change", "price_target", "futures_price", "futures_print",
                           "futures_block", "futures_sweep", "futures_roll", "futures_expiry"});
    form_->addRow(tr("Alert type"), alert_type_);
    alert_status_ = new QComboBox(inputs_);
    alert_status_->addItem(tr("Provider default"), QString());
    for (const auto& status : {"active", "paused", "rate_limit"})
        alert_status_->addItem(status, status);
    form_->addRow(tr("Alert status"), alert_status_);
    mode_ = new QComboBox(inputs_);
    mode_->addItems({tr("Query language"), tr("Structured filters (JSON)")});
    form_->addRow(tr("Filter format"), mode_);
    filter_ = new QPlainTextEdit(inputs_);
    filter_->setObjectName(QStringLiteral("uwAccountFilter"));
    filter_->setMaximumHeight(88);
    form_->addRow(tr("Alert filter"), filter_);
    connect(mode_, &QComboBox::currentIndexChanged, this, &UnusualWhalesAccountPanel::sync_mode);

    auto* lookup = new QHBoxLayout;
    inspect_ = new QPushButton(page);
    inspect_->setObjectName(QStringLiteral("uwAccountInspect"));
    filters_ = new QPushButton(tr("Look up alert filters & access"), page);
    grammar_ = new QPushButton(tr("Look up query grammar"), page);
    example_ = new QPushButton(tr("Use example filter"), page);
    example_->setObjectName(QStringLiteral("uwAccountExampleFilter"));
    for (auto* b : {inspect_, filters_, grammar_, example_})
        lookup->addWidget(b);
    lookup->addStretch();
    body->addLayout(lookup);
    connect(inspect_, &QPushButton::clicked, this, [this] {
        emit inspect_dataset(action() == Action::Alert       ? QStringLiteral("/api/alerts/configuration")
                             : uwaccount::is_stock(action()) ? QStringLiteral("/api/watchlists/stocks")
                                                             : QStringLiteral("/api/watchlists/options"));
    });
    connect(filters_, &QPushButton::clicked, this,
            [this] { emit inspect_dataset(QStringLiteral("/api/alerts/filters")); });
    connect(grammar_, &QPushButton::clicked, this,
            [this] { emit inspect_dataset(QStringLiteral("/api/alerts/query/grammar")); });

    connect(alert_type_, &QComboBox::currentTextChanged, this,
            [this] { example_->setVisible(action() == Action::Alert && !example_filter().isEmpty()); });
    connect(example_, &QPushButton::clicked, this, [this] {
        const QString example = example_filter();
        if (example.isEmpty())
            return;
        mode_->setCurrentIndex(example.startsWith(QLatin1Char('{')) ? 1 : 0);
        filter_->setPlainText(example);
    });

    note_ = new QLabel(page);
    note_->setTextFormat(Qt::PlainText);
    note_->setWordWrap(true);
    body->addWidget(note_);
    review_ = new QPushButton(page);
    review_->setObjectName(QStringLiteral("uwAccountReview"));
    body->addWidget(review_, 0, Qt::AlignLeft);
    connect(review_, &QPushButton::clicked, this, &UnusualWhalesAccountPanel::review);
    status_ = new QLabel(page);
    status_->setObjectName(QStringLiteral("uwAccountStatus"));
    status_->setTextFormat(Qt::PlainText);
    status_->setWordWrap(true);
    body->addWidget(status_);
    output_ = new QPlainTextEdit(page);
    output_->setObjectName(QStringLiteral("uwAccountOutput"));
    output_->setAccessibleName(tr("Account action preview or response"));
    output_->setReadOnly(true);
    body->addWidget(output_, 1);
    connect(action_, &QComboBox::currentIndexChanged, this, &UnusualWhalesAccountPanel::select_action);
    connect(client_, &services::QuantDataClient::account_received, this, [this](const QJsonObject& result) {
        if (!sending_)
            return;
        output_->setPlainText(QString::fromUtf8(QJsonDocument(result).toJson(QJsonDocument::Indented)));
        finish(tr("Unusual Whales accepted the request. Open the account dataset to inspect the resulting state."));
    });
    connect(client_, &services::QuantDataClient::request_failed, this, [this](const QString& reason) {
        if (sending_) {
            finish(tr("%1 Check your account in Data Explorer before resubmitting.").arg(reason));
            sync_credentials();
        }
    });
    credential_watch_ = new QTimer(this);
    credential_watch_->setInterval(500);
    connect(credential_watch_, &QTimer::timeout, this, [this] {
        if (stored_generation_ != SecureStorage::instance().generation())
            sync_credentials();
    });
    select_action();
}

Action UnusualWhalesAccountPanel::action() const {
    return static_cast<Action>(action_->currentData().toInt());
}

QString UnusualWhalesAccountPanel::example_filter() const {
    // These are documented config field names. Editing a template changes only the local draft.
    const QString type = alert_type_->currentText().trimmed();
    if (type == QLatin1String("flow_alerts"))
        return QStringLiteral("where calls and volume > 100");
    if (type == QLatin1String("news"))
        return QStringLiteral(R"({"symbols": "all", "contains": ["FED"]})");
    if (type == QLatin1String("futures_price"))
        return QStringLiteral(R"({"product": "ES", "price_target_upper": 6500})");
    if (type == QLatin1String("futures_print"))
        return QStringLiteral(R"({"product": "ES", "min_size": 100})");
    if (type == QLatin1String("futures_sweep"))
        return QStringLiteral(R"({"product": "NQ", "min_levels": 3})");
    if (type == QLatin1String("futures_block"))
        return QStringLiteral(R"({"product": "ES", "min_qty": 100})");
    if (type == QLatin1String("futures_roll"))
        return QStringLiteral(R"({"product": "ES"})");
    if (type == QLatin1String("futures_expiry"))
        return QStringLiteral(R"({"product": "ES", "days_before": [1, 3]})");
    return {};
}

void UnusualWhalesAccountPanel::sync_mode() {
    filter_->clear();
    filter_->setPlaceholderText(mode_->currentIndex() == 0
                                    ? tr("where calls and volume > 100")
                                    : QStringLiteral("{ \"product\": \"ES\", \"price_target_upper\": 6500 }"));
}
void UnusualWhalesAccountPanel::select_action() {
    const auto a = action();
    const bool alert = a == Action::Alert;
    const bool stocks = uwaccount::is_stock(a);
    const bool name = alert || uwaccount::names_watchlist(a);
    const bool symbols = !alert && !uwaccount::is_removal(a);
    form_->setRowVisible(id_, alert || uwaccount::needs_watchlist_id(a));
    form_->setRowVisible(name_, name);
    form_->setRowVisible(symbols_, symbols);
    form_->setRowVisible(color_, uwaccount::names_watchlist(a));
    for (QWidget* w : QList<QWidget*>{alert_type_, alert_status_, mode_, filter_})
        form_->setRowVisible(w, alert);
    filters_->setVisible(alert);
    grammar_->setVisible(alert);
    example_->setVisible(alert && !example_filter().isEmpty());
    inspect_->setText(alert ? tr("Look up alert configurations & IDs") : tr("Look up watchlists & IDs"));
    QString hint;
    if (alert)
        hint = tr("Leave the ID empty to create an alert. An existing ID updates that alert. Look up the filters your "
                  "account can use or consult the query grammar.");
    else if (uwaccount::is_replacement(a))
        hint = tr("Replacing the whole watchlist removes every existing symbol omitted from your list. Look up its "
                  "current contents first.");
    else if (uwaccount::is_removal(a))
        hint = tr("Deleting removes the entire watchlist from the Unusual Whales account.");
    else if (stocks && !name)
        hint = tr("Only the tickers you list are added or removed. Other tickers stay on the watchlist.");
    else
        hint = stocks ? tr("Unusual Whales checks that each ticker has recent prices.")
                      : tr("Enter OCC option symbols. Unusual Whales checks the expiration and recent options data.");
    note_->setText(hint);
    symbols_->setPlaceholderText(stocks ? tr("SPY, QQQ, NVDA") : tr("AAPL261218C00250000, SPY261218P00500000"));
    id_->clear();
    name_->clear();
    symbols_->clear();
    color_->setCurrentIndex(0);
    alert_status_->setCurrentIndex(0);
    alert_type_->setCurrentIndex(0);
    mode_->setCurrentIndex(0);
    sync_mode();
    if (!live_) {
        if (uwaccount::needs_watchlist_id(a))
            id_->setText("00000000-0000-4000-8000-000000000001");
        if (name)
            name_->setText(alert ? tr("Sample options flow") : tr("Sample watchlist"));
        if (symbols)
            symbols_->setPlainText(stocks ? "SPY, QQQ" : "AAPL261218C00250000");
        if (alert)
            filter_->setPlainText("where calls and volume > 100");
    }
    review_->setProperty("fincept_agent_risk", live_ ? QStringLiteral("account") : QString());
    review_->setText(live_ ? tr("Review account change…") : tr("Preview sample request"));
    status_->setText(live_ ? tr("Provider mode · review the destination and payload before sending.")
                           : tr("Sample mode · previews run locally."));
    output_->clear();
}

Result<uwaccount::Request> UnusualWhalesAccountPanel::draft() const {
    const auto a = action();
    QJsonObject body;
    if (a == Action::Alert) {
        body.insert("name", name_->text().trimmed());
        body.insert("noti_type", alert_type_->currentText().trimmed());
        if (alert_status_->currentIndex() > 0)
            body.insert("status", alert_status_->currentData().toString());
        if (mode_->currentIndex() == 0)
            body.insert("input", filter_->toPlainText().trimmed());
        else {
            QJsonParseError err;
            const auto doc = QJsonDocument::fromJson(filter_->toPlainText().toUtf8(), &err);
            if (err.error != QJsonParseError::NoError || !doc.isObject())
                return Result<uwaccount::Request>::err("Enter a valid JSON object for structured alert filters.");
            body.insert("config", doc.object());
        }
    } else if (!uwaccount::is_removal(a)) {
        if (uwaccount::names_watchlist(a)) {
            body.insert("name", name_->text().trimmed());
            if (color_->currentIndex() > 0)
                body.insert("color", color_->currentData().toString());
        }
        static const QRegularExpression separators(QStringLiteral("[,\\s]+"));
        const QStringList items = symbols_->toPlainText().split(separators, Qt::SkipEmptyParts);
        body.insert(uwaccount::is_stock(a) ? "tickers" : "chains", QJsonArray::fromStringList(items));
    }
    return uwaccount::prepare(a, id_->text(), body);
}

void UnusualWhalesAccountPanel::review() {
    if (sending_ || confirmation_ || !sync_credentials())
        return;
    const auto draft_request = draft();
    if (draft_request.is_err()) {
        status_->setText(QString::fromStdString(draft_request.error()));
        output_->clear();
        return;
    }
    const auto& request = draft_request.value();
    const QString preview = request_text(request);
    output_->setPlainText(preview);
    if (!live_) {
        status_->setText(tr("Sample preview complete. This request was built locally."));
        return;
    }
    if (private_stamp_.isEmpty()) {
        status_->setText(tr("Save a valid Unusual Whales API key before reviewing an account change."));
        return;
    }
    const quint64 context = context_generation_;
    auto* dialog = new QDialog(this);
    confirmation_ = dialog;
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setObjectName(QStringLiteral("uwAccountConfirm"));
    dialog->setWindowTitle(tr("Confirm Unusual Whales account change"));
    auto* layout = new QVBoxLayout(dialog);
    auto* heading = new QLabel(action_->currentText() + QStringLiteral("\n") + note_->text(), dialog);
    heading->setWordWrap(true);
    heading->setTextFormat(Qt::PlainText);
    layout->addWidget(heading);
    auto* payload = new QPlainTextEdit(dialog);
    payload->setReadOnly(true);
    payload->setPlainText(preview);
    layout->addWidget(payload);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, dialog);
    auto* confirm =
        buttons->addButton(uwaccount::is_removal(action()) ? tr("Delete watchlist") : tr("Send account change"),
                           QDialogButtonBox::ActionRole);
    confirm->setProperty("fincept_agent_risk", QStringLiteral("account"));
    confirm->setAutoDefault(false);
    auto* dismiss = buttons->button(QDialogButtonBox::Cancel);
    dismiss->setDefault(true);
    dismiss->setFocus();
    connect(confirm, &QPushButton::clicked, dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    layout->addWidget(buttons);
    dialog->resize(650, 330);
    connect(dialog, &QDialog::finished, this, [this, context, request, stamp = private_stamp_](int result) {
        confirmation_.clear();
        if (context != context_generation_ || !live_ || !isVisible()) {
            if (live_)
                status_->setText(tr("The account view changed. Review the request again before sending."));
            return;
        }
        if (result != QDialog::Accepted)
            return;
        sending_ = true;
        inputs_->setEnabled(false);
        review_->setEnabled(false);
        status_->setText(tr("Sending this account change to Unusual Whales…"));
        client_->submit_account(request, stamp);
    });
    dialog->open();
}

void UnusualWhalesAccountPanel::finish(const QString& message) {
    sending_ = false;
    inputs_->setEnabled(true);
    review_->setEnabled(true);
    status_->setText(message);
}

void UnusualWhalesAccountPanel::cancel() {
    ++context_generation_;
    if (confirmation_)
        confirmation_->reject();
    if (!sending_)
        return;
    client_->cancel();
    finish(tr("Stopped waiting for the account response. Check your account in Data Explorer before resubmitting."));
}

bool UnusualWhalesAccountPanel::sync_credentials() {
    if (!live_)
        return true;
    stored_generation_ = SecureStorage::instance().generation();
    const auto current = client_->account_credential_stamp();
    const QByteArray stamp = current.is_ok() ? current.value() : QByteArray{};
    const bool changed = credential_bound_ && private_stamp_ != stamp;
    credential_bound_ = true;
    private_stamp_ = stamp;
    if (changed) {
        cancel();
        select_action(); // Release private input, response and target IDs belonging to the previous key.
        status_->setText(
            tr("The saved credentials changed. Inspect the account in Data Explorer and enter a new request."));
    }
    return !changed;
}

void UnusualWhalesAccountPanel::set_source(bool live) {
    if (live_ != live) {
        cancel();
        live_ = live;
        credential_bound_ = false;
        private_stamp_.clear();
        select_action();
    }
    if (live_ && isVisible()) {
        sync_credentials();
        credential_watch_->start();
    } else {
        credential_watch_->stop();
    }
}

void UnusualWhalesAccountPanel::hideEvent(QHideEvent* event) {
    cancel();
    credential_watch_->stop();
    if (live_)
        output_->clear();
    QWidget::hideEvent(event);
}
void UnusualWhalesAccountPanel::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (live_) {
        sync_credentials();
        credential_watch_->start();
    }
}

} // namespace fincept::screens
