#include "screens/energy_intelligence/EnergyMarkets.h"

#include "core/events/EventBus.h"
#include "ui/charts/CandleChart.h"
#include "ui/charts/CandleData.h"
#include "ui/widgets/FlowLayout.h"

#include <QAbstractItemView>
#include <QCheckBox>
#include <QComboBox>
#include <QDateEdit>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QHeaderView>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStackedWidget>
#include <QTableWidget>
#include <QTimeZone>
#include <QVBoxLayout>

#include <limits>

namespace fincept::screens {
namespace {
// Keep the action right-aligned on a single line. On a small panel it wraps with the other controls.
class MarketToolRow final : public ui::FlowLayout {
  public:
    MarketToolRow() : ui::FlowLayout(nullptr, 6, 4) { set_compact_hint(true); }

    void setGeometry(const QRect& rect) override {
        ui::FlowLayout::setGeometry(rect);
        if (count() < 2 || !parentWidget())
            return;
        auto* first = itemAt(0);
        auto* last = itemAt(count() - 1);
        auto pos = last->geometry();
        if (first->geometry().top() == pos.top()) {
            if (parentWidget()->layoutDirection() == Qt::RightToLeft)
                pos.moveLeft(rect.left());
            else
                pos.moveRight(rect.right());
            last->setGeometry(pos);
        }
    }
};

QWidget* field_group(QWidget* label, QWidget* control) {
    auto* group = new QWidget;
    auto* pair = new QHBoxLayout(group);
    pair->setContentsMargins(0, 0, 0, 0);
    pair->setSpacing(5);
    pair->addWidget(label);
    pair->addWidget(control);
    return group;
}

QLabel* note(QWidget* parent) {
    auto* label = new QLabel(parent);
    label->setWordWrap(true);
    label->setTextFormat(Qt::PlainText);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return label;
}

QTableWidget* table(QWidget* parent) {
    auto* t = new QTableWidget(parent);
    t->setEditTriggers(QAbstractItemView::NoEditTriggers);
    t->setSelectionBehavior(QAbstractItemView::SelectRows);
    t->setSelectionMode(QAbstractItemView::SingleSelection);
    t->verticalHeader()->hide();
    t->horizontalHeader()->setStretchLastSection(true);
    return t;
}

QString cell(const QJsonValue& value) {
    if (value.isNull() || value.isUndefined())
        return QStringLiteral("—");
    if (value.isArray())
        return QString::fromUtf8(QJsonDocument(value.toArray()).toJson(QJsonDocument::Compact));
    if (value.isDouble())
        return QLocale::c().toString(value.toDouble(), 'g', 15);
    return value.toVariant().toString();
}

void append_cell(QTableWidget* t, int row, int column, const QJsonValue& v) {
    const auto text = cell(v);
    auto* item = new QTableWidgetItem(text);
    item->setToolTip(text);
    t->setItem(row, column, item);
}
} // namespace

EnergyMarkets::EnergyMarkets(QWidget* parent) : QWidget(parent) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(8, 8, 8, 8);
    controls_ = new QWidget(this);
    root->addWidget(controls_, 1);
    auto* main = new QVBoxLayout(controls_);
    main->setContentsMargins(0, 0, 0, 0);
    auto* tools = new MarketToolRow;
    main->addLayout(tools);
    symbol_ = new QComboBox(this);
    symbol_->setMinimumContentsLength(8);
    symbol_->setObjectName("energyMarketSymbol");
    symbol_->setAccessibleName(tr("Watchlist symbol"));
    tools->addWidget(field_group(new QLabel(tr("Watchlist symbol"), this), symbol_));
    auto* add = new QPushButton(tr("Add symbol…"), this);
    remove_ = new QPushButton(tr("Remove"), this);
    tools->addWidget(add);
    tools->addWidget(remove_);
    equity_ = new QPushButton(tr("Open Equity Research"), this);
    equity_->setToolTip(tr("Open the selected symbol in Velo Equity Research using that workspace's data sources"));
    tools->addWidget(equity_);
    connect(equity_, &QPushButton::clicked, this, [this] {
        EventBus::instance().publish(
            "nav.open_symbol",
            {{"screen_id", "equity_research"}, {"symbol", symbol_->currentText()}, {"section", "overview"}});
    });
    info_ = note(this);
    main->addWidget(info_);
    pages_ = new QStackedWidget(this);
    main->addWidget(pages_, 1);
    auto* prices = new QWidget;
    auto* price_layout = new QVBoxLayout(prices);
    price_layout->setContentsMargins(0, 0, 0, 0);
    auto* titles = new QHBoxLayout;
    history_status_ = note(prices);
    titles->addWidget(history_status_, 1);
    import_ = new QPushButton(tr("Import daily prices…"), prices);
    prices_fetch_ = new QPushButton(tr("Fetch daily prices"), prices);
    prices_fetch_->setToolTip(tr("Request up to 100 unadjusted daily bars through the optional Alpha Vantage gateway"));
    connect(prices_fetch_, &QPushButton::clicked, this,
            [this] { request("market_fetch_prices", {{"symbol", symbol_->currentText()}}); });
    auto* price_actions = new QWidget(prices);
    auto* actions = new ui::FlowLayout(price_actions, 6, 4);
    actions->addWidget(prices_fetch_);
    actions->addWidget(import_);
    // The status can wrap while the two buttons share one line on wide panels.
    titles->addWidget(price_actions);
    price_layout->addLayout(titles);
    auto* split = new QSplitter(Qt::Vertical, prices);
    candle_ = new ui::CandleChart(split);
    candle_->set_title(tr("Daily USD price"));
    list_ = table(split);
    list_->setObjectName("energyMarketWatchlist");
    list_->setColumnCount(5);
    list_->setHorizontalHeaderLabels(
        {tr("Symbol"), tr("Company or fund"), tr("Exposure group"), tr("Last close (USD)"), tr("Session")});
    split->addWidget(candle_);
    split->addWidget(list_);
    split->setStretchFactor(0, 2);
    split->setStretchFactor(1, 1);
    price_layout->addWidget(split);
    pages_->addWidget(prices);

    auto* options = new QWidget;
    auto* layout = new QVBoxLayout(options);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* selection = new QHBoxLayout;
    selection->addWidget(new QLabel(tr("Dataset"), options));
    operation_ = new QComboBox(options);
    operation_->setObjectName("energyOptionsDataset");
    operation_->setMinimumContentsLength(10);
    operation_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    selection->addWidget(operation_, 1);
    preview_ = new QPushButton(tr("Preview schema"), options);
    selection->addWidget(preview_);
    layout->addLayout(selection);
    auto* filters = new MarketToolRow;
    auto today = QDateTime::currentDateTimeUtc().toTimeZone(QTimeZone("America/New_York")).date();
    session_ = new QDateEdit(today, options);
    session_->setMaximumDate(today);
    session_->setDisplayFormat("yyyy-MM-dd");
    session_->setCalendarPopup(true);
    filters->addWidget(field_group(new QLabel(tr("Session"), options), session_));
    with_expiry_ = new QCheckBox(tr("Expiration"), options);
    expiry_ = new QDateEdit(today, options);
    expiry_->setDisplayFormat("yyyy-MM-dd");
    expiry_->setCalendarPopup(true);
    filters->addWidget(field_group(with_expiry_, expiry_));
    fetch_ = new QPushButton(tr("Load from gateway"), options);
    filters->addWidget(fetch_);
    layout->addLayout(filters);
    option_note_ = note(options);
    option_status_ = note(options);
    layout->addWidget(option_note_);
    layout->addWidget(option_status_);
    option_table_ = table(options);
    layout->addWidget(option_table_);
    pages_->addWidget(options);
    status_ = note(this);
    root->addWidget(status_);

    connect(add, &QPushButton::clicked, this, &EnergyMarkets::add_symbol);
    connect(remove_, &QPushButton::clicked, this, [this] {
        if (!symbol_->currentText().isEmpty())
            request("market_remove", {{"symbol", symbol_->currentText()}});
    });
    connect(import_, &QPushButton::clicked, this, &EnergyMarkets::import_prices);
    connect(symbol_, &QComboBox::currentIndexChanged, this, &EnergyMarkets::change_symbol);
    connect(list_, &QTableWidget::itemSelectionChanged, this, [this] {
        const auto r = list_->currentRow();
        if (r >= 0 && list_->item(r, 0))
            symbol_->setCurrentText(list_->item(r, 0)->text());
    });
    connect(operation_, &QComboBox::currentIndexChanged, this, [this] {
        option_controls();
        reset_options();
    });
    connect(session_, &QDateEdit::dateChanged, this, [this](const QDate& d) {
        expiry_->setMinimumDate(d);
        reset_options();
    });
    connect(expiry_, &QDateEdit::dateChanged, this, [this] { reset_options(); });
    connect(with_expiry_, &QCheckBox::toggled, this, [this] {
        option_controls();
        reset_options();
    });
    connect(fetch_, &QPushButton::clicked, this, [this] {
        const auto op = operation_->currentData().toJsonObject();
        QJsonObject args{{"operation", op["id"]}, {"symbol", symbol_->currentText()}};
        if (op["uses_date"].toBool())
            args.insert("session", session_->date().toString(Qt::ISODate));
        if (expiry_->isEnabled())
            args.insert("expiry", expiry_->date().toString(Qt::ISODate));
        reset_options();
        request("market_options", args);
    });
    connect(preview_, &QPushButton::clicked, this, [this] {
        const auto path = operation_->currentData().toJsonObject().value("path").toString();
        EventBus::instance().publish(
            "nav.switch_screen",
            {{"screen_id", "options_flow"}, {"section", "dataset_preview"}, {"focus", path}, {"exclusive", true}});
    });
}

void EnergyMarkets::request(const QString& action, const QJsonObject& args) {
    if (!pending_.isEmpty())
        return;
    pending_ = action;
    controls_->setEnabled(false);
    const bool gateway = action == "market_options" || action == "market_fetch_prices";
    status_->setText(gateway ? tr("Requesting one dataset from the local gateway…") : tr("Reading local market data…"));
    emit requested(action, args);
}

void EnergyMarkets::set_section(const QString& slug) {
    section_ = slug;
    pages_->setCurrentIndex(slug == "options" ? 1 : 0);
    if (!loaded_) {
        request("market_overview");
    } else if (slug == "markets" && history_symbol_ != symbol_->currentText()) {
        reload_history();
    }
}

void EnergyMarkets::option_controls() {
    const auto op = operation_->currentData().toJsonObject();
    const bool required = op["needs_expiry"].toBool();
    with_expiry_->setEnabled(op["optional_expiry"].toBool());
    if (required || !op["optional_expiry"].toBool()) {
        QSignalBlocker hold(with_expiry_);
        with_expiry_->setChecked(required);
    }
    session_->setEnabled(op["uses_date"].toBool());
    expiry_->setEnabled(required || (op["optional_expiry"].toBool() && with_expiry_->isChecked()));
    fetch_->setEnabled(!symbol_->currentText().isEmpty() && !op.isEmpty());
    preview_->setEnabled(!op.isEmpty());
    option_note_->setText(op.value("notes").toString());
}

void EnergyMarkets::reset_options() {
    option_table_->clear();
    const auto schema = operation_->currentData().toJsonObject().value("schema").toArray();
    option_table_->setColumnCount(2);
    option_table_->setHorizontalHeaderLabels({tr("Available provider field"), tr("Meaning")});
    option_table_->setRowCount(schema.size());
    for (int i = 0; i < schema.size(); ++i) {
        const auto field = schema[i].toObject();
        append_cell(option_table_, i, 0, field["field"]);
        append_cell(option_table_, i, 1, field["description"]);
    }
    option_table_->resizeColumnsToContents();
    option_status_->setText(tr("Choose Load from gateway to request a REST snapshot. The optional local gateway holds "
                               "your Unusual Whales token. Preview schema works offline."));
}

void EnergyMarkets::change_symbol() {
    const auto row = symbol_->currentData().toJsonObject();
    if (symbol_->currentIndex() >= 0) {
        QSignalBlocker hold(list_);
        list_->selectRow(symbol_->currentIndex());
    }
    info_->setText(row.isEmpty() ? tr("Add a symbol to begin.")
                                 : tr("%1  ·  %2").arg(row["name"].toString(), row["exposure"].toString()));
    info_->setToolTip(row["reference"].toString());
    remove_->setEnabled(!row.isEmpty());
    equity_->setEnabled(!row.isEmpty());
    import_->setEnabled(!row.isEmpty());
    prices_fetch_->setEnabled(!row.isEmpty());
    option_controls();
    reset_options();
    if (section_ == "markets" && (row.isEmpty() || history_symbol_ != symbol_->currentText()))
        reload_history();
}

void EnergyMarkets::reload_history() {
    candle_->set_candles({});
    candle_->hide();
    history_symbol_.clear();
    history_status_->setText(
        tr("Fetch daily USD prices through the Alpha Vantage gateway or import authorized OHLC data."));
    if (!symbol_->currentText().isEmpty())
        request("market_history", {{"symbol", symbol_->currentText()}});
}

void EnergyMarkets::render_universe(const QJsonArray& entries, const QJsonArray& operations) {
    const auto old = symbol_->currentText();
    const auto old_op = operation_->currentData().toJsonObject().value("id");
    QSignalBlocker s(symbol_), o(operation_), l(list_);
    symbol_->clear();
    list_->setRowCount(entries.size());
    int rownum = 0;
    for (const auto& v : entries) {
        const auto row = v.toObject();
        symbol_->addItem(row["symbol"].toString(), row);
        int column = 0;
        for (const auto* key : {"symbol", "name", "category", "close", "last_session"})
            append_cell(list_, rownum, column++, row[key]);
        ++rownum;
    }
    const int idx = symbol_->findText(old.isEmpty() ? QStringLiteral("USO") : old);
    if (idx >= 0)
        symbol_->setCurrentIndex(idx);
    if (symbol_->currentIndex() >= 0)
        list_->selectRow(symbol_->currentIndex());
    list_->resizeColumnsToContents();
    operation_->clear();
    for (const auto& v : operations) {
        const auto row = v.toObject();
        operation_->addItem(row["name"].toString(), row);
        if (row["id"] == old_op)
            operation_->setCurrentIndex(operation_->count() - 1);
    }
}

void EnergyMarkets::accept(const QString& action, const QJsonObject& result) {
    if (pending_ != action || action.isEmpty())
        return;
    pending_.clear();
    controls_->setEnabled(true);
    if (!result.value("error").toString().isEmpty()) {
        status_->setText(result.value("error").toString());
        return;
    }
    status_->setText(result.value("message").toString());
    if (action == "market_history") {
        const auto name = result["symbol"].toString();
        if (name != symbol_->currentText())
            return;
        history_symbol_ = name;
        const auto rows = result["rows"].toArray();
        if (rows.isEmpty())
            return;
        QVector<ui::CandleData> data;
        bool any_volume = false;
        for (const auto& v : rows) {
            const auto r = v.toObject();
            const auto day = QDate::fromString(r["date"].toString(), Qt::ISODate);
            if (!day.isValid())
                continue;
            any_volume |= r["volume"].isDouble();
            // Noon UTC keeps the labeled trading date on the US cash exchange calendar.
            data.append({QDateTime(day, QTime(12, 0), QTimeZone::UTC).toSecsSinceEpoch(), r["open"].toDouble(),
                         r["high"].toDouble(), r["low"].toDouble(), r["close"].toDouble(),
                         r["volume"].isDouble() ? r["volume"].toDouble() : std::numeric_limits<double>::quiet_NaN()});
        }
        const auto latest = rows.last().toObject();
        candle_->set_title(tr("%1 daily OHLC · USD").arg(name));
        candle_->set_candles(data);
        candle_->setVisible(!data.isEmpty());
        candle_->set_show_volume(any_volume);
        history_status_->setText(tr("%1 of %2 sessions  ·  Through %3  ·  %4  ·  %5  ·  Imported %6")
                                     .arg(data.size())
                                     .arg(result["total"].toInt())
                                     .arg(latest["date"].toString(), latest["source"].toString(),
                                          latest["adjustment"].toString(), latest["updated_at"].toString()));
    } else if (action == "market_options") {
        render_options(result);
    } else {
        loaded_ = true;
        render_universe(result["watchlist"].toArray(), result["operations"].toArray());
        history_symbol_.clear();
        change_symbol();
    }
}

void EnergyMarkets::render_options(const QJsonObject& data) {
    auto fields = data["fields"].toArray();
    auto rows = data["rows"].toArray();
    option_table_->setColumnCount(fields.size());
    QStringList names;
    for (const auto& field : fields)
        names << field.toString().replace('_', ' ');
    option_table_->setHorizontalHeaderLabels(names);
    option_table_->setRowCount(rows.size());
    for (int i = 0; i < rows.size(); ++i) {
        const auto r = rows[i].toObject();
        for (int j = 0; j < fields.size(); ++j)
            append_cell(option_table_, i, j, r[fields[j].toString()]);
    }
    option_table_->resizeColumnsToContents();
    option_status_->setText(
        tr("%1  ·  %2  ·  %3 of %4 returned rows  ·  Retrieved %5 UTC%6")
            .arg(data["symbol"].toString(), data["source"].toString())
            .arg(rows.size())
            .arg(data["returned"].toInt())
            .arg(data["retrieved_at"].toString(), data["cached"].toBool() ? tr(" (cached)") : QString()));
}

void EnergyMarkets::add_symbol() {
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Add watchlist symbol"));
    QFormLayout form(&dialog);
    QLineEdit ticker, name, exposure;
    ticker.setMaxLength(15);
    name.setMaxLength(120);
    exposure.setMaxLength(240);
    form.addRow(tr("US-listed ticker"), &ticker);
    form.addRow(tr("Company or fund"), &name);
    form.addRow(tr("Exposure"), &exposure);
    QDialogButtonBox buttons(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    form.addRow(&buttons);
    connect(&buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() == QDialog::Accepted)
        request("market_add", {{"symbol", ticker.text()}, {"name", name.text()}, {"exposure", exposure.text()}});
}

void EnergyMarkets::import_prices() {
    const auto path = QFileDialog::getOpenFileName(this, tr("Select authorized daily USD price history"), {},
                                                   tr("CSV files (*.csv)"));
    if (path.isEmpty())
        return;
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Import %1 daily prices").arg(symbol_->currentText()));
    QFormLayout form(&dialog);
    QLineEdit source;
    source.setText(symbol_->currentData().toJsonObject()["source"].toString());
    QComboBox basis;
    basis.addItems({"Unadjusted", "Split-adjusted", "Split and dividend-adjusted", "Unknown"});
    const auto existing = symbol_->currentData().toJsonObject()["adjustment"].toString();
    basis.setCurrentText(existing.isEmpty() ? QStringLiteral("Unknown") : existing);
    form.addRow(tr("Licensed source"), &source);
    form.addRow(tr("Adjustment basis"), &basis);
    auto* hint = note(&dialog);
    hint->setText(tr("CSV columns: date, open, high, low, close and optional volume, symbol or currency. Dates use "
                     "YYYY-MM-DD. An overlapping session updates that bar."));
    form.addRow(hint);
    QDialogButtonBox buttons(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    form.addRow(&buttons);
    connect(&buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() == QDialog::Accepted)
        request("market_import", {{"symbol", symbol_->currentText()},
                                  {"path", path},
                                  {"source", source.text()},
                                  {"adjustment", basis.currentText()}});
}
} // namespace fincept::screens
