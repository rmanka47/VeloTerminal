#include "screens/options_flow/UnusualWhalesExplorer.h"

#include "services/quant_data/QuantDataClient.h"
#include "services/unusual_whales/FullTapeDownload.h"
#include "services/unusual_whales/UnusualWhalesChatDraft.h"
#include "storage/secure/SecureStorage.h"
#include "ui/navigation/search/SearchActions.h"

#include <QComboBox>
#include <QDateTime>
#include <QFileDialog>
#include <QFormLayout>
#include <QHeaderView>
#include <QHideEvent>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace fincept::screens {
namespace {
constexpr int display_rows = 100;
constexpr int display_columns = 40;

QString json_text(const QJsonValue& v, QJsonDocument::JsonFormat format) {
    if (v.isArray())
        return QString::fromUtf8(QJsonDocument(v.toArray()).toJson(format));
    if (v.isObject())
        return QString::fromUtf8(QJsonDocument(v.toObject()).toJson(format));
    if (v.isNull())
        return QStringLiteral("null");
    return v.toVariant().toString();
}
} // namespace

UnusualWhalesExplorer::UnusualWhalesExplorer(QWidget* parent)
    : QWidget(parent), client_(new services::QuantDataClient(this)), tape_(new services::FullTapeDownload(this)) {
    setObjectName(QStringLiteral("uwExplorer"));
    auto* top = new QVBoxLayout(this);
    top->setContentsMargins(4, 4, 4, 4);
    auto* filters = new QHBoxLayout;
    search_ = new QLineEdit(this);
    search_->setObjectName(QStringLiteral("uwDatasetSearch"));
    search_->setAccessibleName(tr("Search Unusual Whales datasets"));
    search_->setPlaceholderText(tr("Search datasets, e.g. futures, vanna, OI, darkpool"));
    search_->setClearButtonEnabled(true);
    category_ = new QComboBox(this);
    category_->setAccessibleName(tr("Dataset category"));
    category_->addItem(tr("All categories"));
    QStringList groups;
    for (const auto& d : unusualwhales::datasets())
        if (!groups.contains(d.group))
            groups.append(d.group);
    groups.sort(Qt::CaseInsensitive);
    category_->addItems(groups);
    filters->addWidget(search_, 2);
    filters->addWidget(category_, 1);
    auto* quick = new QComboBox(this);
    quick->setObjectName(QStringLiteral("uwQuickPicks"));
    quick->setAccessibleName(tr("Options and futures quick picks"));
    quick->addItem(tr("Options & futures quick picks"));
    const auto add_pick = [quick](const QString& label, const char* path) {
        quick->addItem(label, QString::fromLatin1(path));
    };
    add_pick(tr("Market Tide"), "/api/market/market-tide");
    add_pick(tr("Gamma walls and flips"), "/api/stock/{ticker}/gex-levels");
    add_pick(tr("Hottest options chains"), "/api/screener/option-contracts");
    add_pick(tr("Open interest changes"), "/api/stock/{ticker}/oi-change");
    add_pick(tr("Multi-leg trades"), "/api/option-trades/multi-leg");
    add_pick(tr("IV rank"), "/api/stock/{ticker}/iv-rank");
    add_pick(tr("IV term structure"), "/api/stock/{ticker}/volatility/term-structure");
    add_pick(tr("Dark pool trades"), "/api/darkpool/{ticker}");
    add_pick(tr("CME contracts"), "/api/futures/contracts");
    add_pick(tr("CME candles"), "/api/futures/{contract}/candles");
    add_pick(tr("CME time & sales"), "/api/futures/{contract}/trades");
    add_pick(tr("CME futures flow"), "/api/futures/flow");
    connect(quick, &QComboBox::activated, this, [this, quick](int index) {
        if (index > 0)
            select_operation(quick->itemData(index).toString());
        quick->setCurrentIndex(0);
    });
    filters->addWidget(quick);
    top->addLayout(filters);
    picker_ = new QComboBox(this);
    picker_->setObjectName(QStringLiteral("uwDataset"));
    picker_->setAccessibleName(tr("Research dataset"));
    picker_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    top->addWidget(picker_);
    description_ = new QLabel(this);
    description_->setWordWrap(true);
    description_->setTextFormat(Qt::RichText);
    description_->setOpenExternalLinks(true);
    description_->setTextInteractionFlags(Qt::TextBrowserInteraction);
    top->addWidget(description_);
    auto* split = new QSplitter(Qt::Horizontal, this);
    inputs_ = new QScrollArea(split);
    inputs_->setWidgetResizable(true);
    inputs_->setMinimumWidth(150);
    auto* right = new QWidget(split);
    auto* body = new QVBoxLayout(right);
    body->setContentsMargins(2, 0, 0, 0);
    auto* actions = new QHBoxLayout;
    load_ = new QPushButton(right);
    load_->setObjectName(QStringLiteral("uwLoadDataset"));
    next_request_ = new QPushButton(tr("Fetch next API page"), right);
    actions->addWidget(load_);
    actions->addWidget(next_request_);
    cancel_tape_ = new QPushButton(tr("Cancel download"), right);
    cancel_tape_->hide();
    actions->addWidget(cancel_tape_);
    actions->addStretch();
    body->addLayout(actions);
    status_ = new QLabel(right);
    status_->setObjectName(QStringLiteral("uwDatasetStatus"));
    status_->setWordWrap(true);
    status_->setTextFormat(Qt::PlainText);
    body->addWidget(status_);
    auto* results = new QSplitter(Qt::Vertical, right);
    table_ = new QTableWidget(results);
    table_->setObjectName(QStringLiteral("uwResearchTable"));
    table_->setAccessibleName(tr("Dataset results"));
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    table_->verticalHeader()->setDefaultSectionSize(24);
    table_->horizontalHeader()->setDefaultSectionSize(126);
    detail_ = new QPlainTextEdit(results);
    detail_->setAccessibleName(tr("Selected row or full provider response"));
    detail_->setReadOnly(true);
    results->setStretchFactor(0, 3);
    results->setStretchFactor(1, 1);
    body->addWidget(results, 1);
    auto* paging = new QHBoxLayout;
    previous_rows_ = new QPushButton(tr("Previous rows"), right);
    next_rows_ = new QPushButton(tr("More rows"), right);
    full_response_ = new QPushButton(tr("Response details"), right);
    paging->addWidget(previous_rows_);
    paging->addWidget(next_rows_);
    paging->addStretch();
    ask_row_ = new QPushButton(tr("Ask about row…"), right);
    ask_row_->setObjectName(QStringLiteral("uwAskRow"));
    ask_row_->setToolTip(
        tr("Open an editable draft in Velo AI Chat. Review it before sending to your selected model."));
    paging->addWidget(ask_row_);
    paging->addWidget(full_response_);
    body->addLayout(paging);
    split->setStretchFactor(1, 1);
    split->setSizes({230, 720});
    top->addWidget(split, 1);

    connect(ask_row_, &QPushButton::clicked, this, [this] { ask_about_row(); });
    connect(cancel_tape_, &QPushButton::clicked, this, [this] { cancel(); });
    connect(tape_, &services::FullTapeDownload::progress, this, [this](qint64 amount, qint64 total) {
        if (!downloading_)
            return;
        const QString received = QString::number(amount / (1024. * 1024.), 'f', 1);
        status_->setText(
            total > 0 ? tr("Downloaded %1 of %2 MiB…").arg(received, QString::number(total / (1024. * 1024.), 'f', 1))
                      : tr("Downloaded %1 MiB…").arg(received));
    });
    connect(tape_, &services::FullTapeDownload::saved, this, [this](const QString& destination) {
        if (!downloading_)
            return;
        downloading_ = false;
        cancel_tape_->hide();
        load_->setEnabled(true);
        status_->setText(tr("Saved the historical full tape to %1.").arg(destination));
    });
    connect(tape_, &services::FullTapeDownload::failed, this, [this](const QString& reason) {
        if (!downloading_)
            return;
        downloading_ = false;
        cancel_tape_->hide();
        load_->setEnabled(true);
        status_->setText(reason);
    });
    connect(search_, &QLineEdit::textChanged, this, [this] { filter_datasets(); });
    connect(category_, &QComboBox::currentIndexChanged, this, [this] { filter_datasets(); });
    connect(picker_, &QComboBox::currentIndexChanged, this, [this] { select_dataset(); });
    connect(load_, &QPushButton::clicked, this, [this] { load(); });
    connect(next_request_, &QPushButton::clicked, this, [this] { next_provider_page(); });
    connect(previous_rows_, &QPushButton::clicked, this, [this] {
        --local_page_;
        render_page();
    });
    connect(next_rows_, &QPushButton::clicked, this, [this] {
        ++local_page_;
        render_page();
    });
    connect(full_response_, &QPushButton::clicked, this, [this] {
        // Full response JSON is available on explicit request, including top-level metadata.
        detail_->setPlainText(json_text(response_, QJsonDocument::Indented));
    });
    connect(table_, &QTableWidget::currentCellChanged, this, [this] { select_row(); });
    connect(client_, &services::QuantDataClient::research_received, this, [this](const QJsonObject& response) {
        if (!loading_ || !live_ || !dataset_)
            return;
        loading_ = false;
        response_ = response;
        retrieved_ = QDateTime::currentDateTimeUtc();
        schema_ = false;
        next_inputs_ = unusualwhales::next_inputs(*dataset_, read_inputs(), response_);
        show_rows(unusualwhales::result_rows(response_));
        next_request_->setEnabled(!next_inputs_.isEmpty());
        load_->setEnabled(true);
        full_response_->setEnabled(true);
        status_->setText(tr("Unusual Whales returned %1 rows. Retrieved %2 UTC. Select a row for all fields.")
                             .arg(rows_.size())
                             .arg(retrieved_.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"))));
    });
    connect(client_, &services::QuantDataClient::request_failed, this, [this](const QString& message) {
        if (!loading_)
            return;
        loading_ = false;
        load_->setEnabled(live_ && has_key_);
        status_->setText(message);
    });
    filter_datasets();
}

void UnusualWhalesExplorer::select_operation(const QString& path) {
    const auto& list = unusualwhales::datasets();
    const auto it = std::find_if(list.cbegin(), list.cend(), [&](const auto& dataset) { return dataset.path == path; });
    if (it == list.cend())
        return;
    QSignalBlocker hold_search(search_), hold_category(category_);
    search_->clear();
    category_->setCurrentText(it->group);
    filter_datasets();
    picker_->setCurrentIndex(picker_->findData(static_cast<int>(std::distance(list.cbegin(), it))));
}

void UnusualWhalesExplorer::filter_datasets() {
    const QString old = dataset_ ? dataset_->path : QStringLiteral("/api/market/market-tide");
    const auto& list = unusualwhales::datasets();
    QString needle = search_->text().simplified().toLower();
    if (needle == QLatin1String("gamma"))
        needle = QStringLiteral("gex");
    if (needle == QLatin1String("open interest"))
        needle = QStringLiteral("oi");
    if (needle == QLatin1String("sweeps"))
        needle = QStringLiteral("sweep");
    if (needle == QLatin1String("dark pool"))
        needle = QStringLiteral("darkpool");
    int keep = -1;
    {
        QSignalBlocker block(picker_);
        picker_->clear();
        for (int i = 0; i < list.size(); ++i) {
            const auto& d = list[i];
            if (d.personal && category_->currentText() != d.group)
                continue;
            if (category_->currentIndex() > 0 && d.group != category_->currentText())
                continue;
            const bool match = d.title.contains(needle, Qt::CaseInsensitive) ||
                               d.group.contains(needle, Qt::CaseInsensitive) ||
                               d.path.contains(needle, Qt::CaseInsensitive);
            if (!match && !d.fields.keys().join(' ').contains(needle, Qt::CaseInsensitive))
                continue;
            picker_->addItem(QStringLiteral("%1  ·  %2").arg(d.group, d.title), i);
            if (d.path == old)
                keep = picker_->count() - 1;
        }
        picker_->setCurrentIndex(keep >= 0 ? keep : (picker_->count() ? 0 : -1));
    }
    select_dataset();
}

void UnusualWhalesExplorer::select_dataset() {
    cancel();
    const int index = picker_->currentIndex();
    dataset_ = index >= 0 ? &unusualwhales::datasets().at(picker_->currentData().toInt()) : nullptr;
    make_inputs();
    if (dataset_) {
        const QString doc = dataset_->documentation.toString().toHtmlEscaped();
        description_->setText(QStringLiteral("%1 &nbsp; %2 &nbsp; <a href=\"%3\">%4</a>")
                                  .arg(dataset_->path.toHtmlEscaped(), dataset_->access.toHtmlEscaped(), doc,
                                       tr("Provider documentation")));
    } else
        description_->clear();
    input_changed();
}

void UnusualWhalesExplorer::make_inputs() {
    fields_.clear();
    delete inputs_->takeWidget();
    auto* panel = new QWidget;
    auto* form = new QFormLayout(panel);
    form->setRowWrapPolicy(QFormLayout::WrapAllRows);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    if (dataset_ && dataset_->parameters.isEmpty())
        form->addRow(new QLabel(tr("No request filters."), panel));
    if (dataset_)
        for (const auto& p : dataset_->parameters) {
            const QString name = p.value("name").toString();
            const QString type = p.value("type").toString();
            const auto choices = p.value("choices").toArray();
            QWidget* widget;
            if (type != QLatin1String("array") && (!choices.isEmpty() || type == QLatin1String("boolean"))) {
                auto* combo = new QComboBox(panel);
                combo->addItem(QString(), QString());
                if (choices.isEmpty())
                    combo->addItems({QStringLiteral("true"), QStringLiteral("false")});
                else
                    for (const auto& entry : choices)
                        combo->addItem(entry.toVariant().toString());
                connect(combo, &QComboBox::currentIndexChanged, this, [this] { input_changed(); });
                widget = combo;
            } else {
                auto* field = new QLineEdit(panel);
                field->setMaxLength(2048);
                QString hint = p.value("example").toString();
                if (type == QLatin1String("date"))
                    hint = QStringLiteral("YYYY-MM-DD");
                if (type == QLatin1String("array")) {
                    QStringList labels;
                    for (const auto& e : choices)
                        labels.append(e.toVariant().toString());
                    hint = labels.isEmpty() ? tr("Comma-separated values") : labels.join(QStringLiteral(", "));
                }
                field->setPlaceholderText(hint);
                field->setText(unusualwhales::recommended_value(p));
                connect(field, &QLineEdit::textChanged, this, [this] { input_changed(); });
                widget = field;
            }
            widget->setObjectName(QStringLiteral("uwParam_") + name);
            widget->setAccessibleName(name);
            QStringList tips{type};
            if (p.contains("min"))
                tips.append(tr("Min %1").arg(p.value("min").toVariant().toString()));
            if (p.contains("max"))
                tips.append(tr("Max %1").arg(p.value("max").toVariant().toString()));
            if (p.contains("default"))
                tips.append(tr("Provider default %1").arg(p.value("default").toVariant().toString()));
            if (type == QLatin1String("array") && !choices.isEmpty()) {
                QStringList labels;
                for (const auto& e : choices)
                    labels.append(e.toVariant().toString());
                tips.append(labels.join(QStringLiteral(", ")));
            }
            widget->setToolTip(tips.join(QStringLiteral(" · ")));
            fields_.insert(name, widget);
            form->addRow(p.value("required").toBool() ? tr("%1 (required)").arg(name) : name, widget);
        }
    inputs_->setWidget(panel);
}

void UnusualWhalesExplorer::set_source(bool live, bool has_key) {
    const quint64 generation = live ? SecureStorage::instance().generation() : 0;
    if (live_ == live && has_key_ == has_key && generation == credential_generation_)
        return;
    credential_generation_ = generation;
    live_ = live;
    has_key_ = has_key;
    input_changed();
}

void UnusualWhalesExplorer::hideEvent(QHideEvent* event) {
    cancel();
    if (live_ && dataset_ && dataset_->personal)
        input_changed();
    QWidget::hideEvent(event);
}

void UnusualWhalesExplorer::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (live_ && credential_generation_ != SecureStorage::instance().generation()) {
        const auto key = client_->has_api_key();
        set_source(true, key.is_ok() && key.value());
    }
}

void UnusualWhalesExplorer::cancel() {
    client_->cancel();
    if (downloading_) {
        downloading_ = false;
        tape_->cancel();
        cancel_tape_->hide();
        load_->setEnabled(live_ && has_key_);
        status_->setText(tr("Download canceled."));
    }
    if (loading_) {
        loading_ = false;
        status_->setText(tr("Request canceled."));
        load_->setEnabled(live_ && has_key_ && dataset_ && dataset_->file_type.isEmpty());
    }
}

void UnusualWhalesExplorer::input_changed() {
    cancel();
    clear_results();
    const bool archive = dataset_ && !dataset_->file_type.isEmpty();
    const QString risk = live_ ? QStringLiteral("spend") : QString();
    load_->setProperty("fincept_agent_risk", risk);
    next_request_->setProperty("fincept_agent_risk", risk);
    load_->setText(archive ? tr("Save full tape ZIP…")
                   : live_ ? tr("Fetch from Unusual Whales")
                           : tr("Show offline preview"));
    load_->setEnabled(dataset_ && (archive ? live_ && has_key_ : (!live_ || has_key_)));
    if (!dataset_)
        status_->setText(tr("No matching datasets."));
    else if (!dataset_->file_type.isEmpty())
        status_->setText(
            tr("Historical full tape is a ZIP archive. Choose a trading date and destination to download with your "
               "token. Access depends on your plan’s lookback. Trial accounts are limited to the last 30 days."));
    else if (!live_)
        show_offline();
    else if (dataset_->personal && has_key_)
        status_->setText(tr("Personal Unusual Whales account data. Fetch to view it in this terminal."));
    else
        status_->setText(has_key_ ? tr("Set the request filters, then fetch. Your API entitlements apply.")
                                  : tr("Save your Unusual Whales API token above to request this dataset."));
}

void UnusualWhalesExplorer::clear_results() {
    schema_ = true;
    retrieved_ = {};
    applied_.clear();
    ask_row_->setEnabled(false);
    rows_ = {};
    response_ = {};
    columns_.clear();
    next_inputs_.clear();
    local_page_ = 0;
    table_->clear();
    table_->setRowCount(0);
    table_->setColumnCount(0);
    detail_->clear();
    full_response_->setEnabled(false);
    next_request_->setEnabled(false);
    previous_rows_->setEnabled(false);
    next_rows_->setEnabled(false);
}

unusualwhales::Inputs UnusualWhalesExplorer::read_inputs() const {
    unusualwhales::Inputs values;
    for (auto it = fields_.cbegin(); it != fields_.cend(); ++it) {
        QString value;
        if (auto* line = qobject_cast<QLineEdit*>(it.value()))
            value = line->text().trimmed();
        else if (auto* combo = qobject_cast<QComboBox*>(it.value()))
            value = combo->currentText();
        if (!value.isEmpty())
            values.insert(it.key(), value);
    }
    return values;
}

void UnusualWhalesExplorer::load() {
    if (!dataset_ || loading_ || downloading_)
        return;
    if (!dataset_->file_type.isEmpty()) {
        save_tape();
        return;
    }
    if (!live_) {
        show_offline();
        return;
    }
    if (!has_key_)
        return;
    clear_results();
    const auto request = unusualwhales::request_for(*dataset_, read_inputs());
    if (!request.error.isEmpty()) {
        status_->setText(request.error);
        return;
    }
    applied_ = read_inputs();
    loading_ = true;
    status_->setText(tr("Requesting %1 from Unusual Whales…").arg(dataset_->title));
    load_->setEnabled(false);
    client_->fetch_research(request.url);
}

void UnusualWhalesExplorer::show_offline() {
    auto rows = unusualwhales::sample_rows(*dataset_);
    schema_ = rows.isEmpty();
    if (!rows.isEmpty())
        status_->setText(tr("Fictional example rows. Live request filters do not change this fixed preview."));
    else {
        rows = unusualwhales::field_rows(*dataset_);
        status_->setText(
            rows.isEmpty()
                ? tr("The provider returns a variable response shape. Fetch this dataset with an entitled token to see "
                     "its fields.")
                : tr("Offline schema preview. These are field names and data types from the provider specification."));
    }
    show_rows(rows);
}

void UnusualWhalesExplorer::show_rows(const QJsonArray& rows) {
    rows_ = rows;
    columns_ = unusualwhales::result_columns(rows);
    local_page_ = 0;
    render_page();
}

void UnusualWhalesExplorer::render_page() {
    const int start = local_page_ * display_rows;
    const int count = std::min<int>(display_rows, rows_.size() - start);
    table_->setUpdatesEnabled(false);
    table_->clear();
    const auto visible = columns_.mid(0, display_columns);
    table_->setColumnCount(visible.size());
    table_->setHorizontalHeaderLabels(visible);
    table_->setRowCount(count);
    for (int r = 0; r < count; ++r) {
        table_->setVerticalHeaderItem(r, new QTableWidgetItem(QString::number(start + r + 1)));
        const auto row = rows_.at(start + r).toObject();
        for (int c = 0; c < visible.size(); ++c) {
            const auto value = row.value(visible.at(c));
            QString shown = value.isObject()  ? tr("{object}")
                            : value.isArray() ? tr("[%1 values]").arg(value.toArray().size())
                                              : json_text(value, QJsonDocument::Compact);
            if (shown.size() > 140)
                shown = shown.left(139) + QChar(0x2026);
            table_->setItem(r, c, new QTableWidgetItem(shown));
        }
    }
    table_->setUpdatesEnabled(true);
    detail_->clear();
    if (count > 0 && !visible.isEmpty())
        table_->setCurrentCell(0, 0);
    previous_rows_->setEnabled(local_page_ > 0);
    next_rows_->setEnabled(start + count < rows_.size());
}

void UnusualWhalesExplorer::select_row() {
    ask_row_->setEnabled(!selected_draft().isEmpty());
    if (table_->currentRow() < 0)
        return;
    const int index = local_page_ * display_rows + table_->currentRow();
    if (index < rows_.size())
        detail_->setPlainText(json_text(rows_.at(index), QJsonDocument::Indented));
}

QString UnusualWhalesExplorer::selected_draft() const {
    const int index = local_page_ * display_rows + table_->currentRow();
    if (!dataset_ || dataset_->personal || schema_ || loading_ || table_->currentRow() < 0 || index >= rows_.size())
        return {};
    return unusualwhales::row_chat_draft(*dataset_, applied_, rows_[index].toObject(), !live_, retrieved_);
}

void UnusualWhalesExplorer::ask_about_row() {
    const QString draft = selected_draft();
    if (!draft.isEmpty())
        ui::search::actions::ask_ai({window(), false}, draft, ui::search::actions::DraftMode::AppendReadOnly);
}

void UnusualWhalesExplorer::save_tape() {
    if (!live_ || !has_key_)
        return;
    const QDate session = QDate::fromString(read_inputs().value(QStringLiteral("date")), Qt::ISODate);
    if (!session.isValid()) {
        status_->setText(tr("Enter a valid trading date in YYYY-MM-DD format."));
        return;
    }
    const QString dest = QFileDialog::getSaveFileName(
        this, tr("Save Unusual Whales historical full tape"),
        QStringLiteral("Unusual-Whales-Options-%1.zip").arg(session.toString(Qt::ISODate)), tr("ZIP archives (*.zip)"));
    if (dest.isEmpty() || !live_ || !has_key_ || !dataset_ || dataset_->file_type.isEmpty())
        return;
    downloading_ = true;
    load_->setEnabled(false);
    cancel_tape_->show();
    status_->setText(tr("Starting full-tape download…"));
    tape_->start(session, dest);
}

void UnusualWhalesExplorer::next_provider_page() {
    if (!live_ || next_inputs_.isEmpty() || loading_)
        return;
    const auto values = next_inputs_;
    for (auto it = values.cbegin(); it != values.cend(); ++it) {
        if (auto* field = qobject_cast<QLineEdit*>(fields_.value(it.key()))) {
            QSignalBlocker block(field);
            field->setText(it.value());
        }
    }
    load();
}
} // namespace fincept::screens
