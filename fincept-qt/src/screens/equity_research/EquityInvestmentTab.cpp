#include "screens/equity_research/EquityInvestmentTab.h"

#include "core/events/EventBus.h"
#include "core/profile/ProfilePaths.h"
#include "python/PythonRunner.h"
#include "storage/repositories/WatchlistRepository.h"
#include "ui/theme/Theme.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QSaveFile>
#include <QSignalBlocker>
#include <QTabWidget>
#include <QTableWidget>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

namespace fincept::screens {
namespace {
const QStringList cases{"Bear", "Base", "Bull"};
const QStringList keys{"growth",   "margin", "capex", "dilution", "discount",
                       "terminal", "delay",  "burn",  "raise_m",  "issue_price"};
const QStringList event_keys{"project", "stage", "evidence_date", "due", "source", "note"};
const QStringList metric_keys{
    "revenue",          "cfo",    "capex",       "fcf", "cash", "debt", "debt_current", "debt_long",
    "short_borrowings", "shares", "share_change"};

QTableWidget* table(QWidget* parent, const QStringList& columns, bool editable = false) {
    auto* t = new QTableWidget(0, columns.size(), parent);
    t->setHorizontalHeaderLabels(columns);
    t->setAlternatingRowColors(true);
    t->setWordWrap(false);
    t->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    t->verticalHeader()->setMinimumSectionSize(22);
    t->verticalHeader()->setDefaultSectionSize(24);
    t->horizontalHeader()->setDefaultSectionSize(120);
    t->verticalHeader()->setVisible(false);
    t->setSelectionBehavior(QAbstractItemView::SelectRows);
    if (!editable)
        t->setEditTriggers(QAbstractItemView::NoEditTriggers);
    t->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    t->horizontalHeader()->setStretchLastSection(true);
    return t;
}
void cells(QTableWidget* grid, int row, const QStringList& parts) {
    for (int i = 0; i < parts.size(); ++i) {
        auto* item = new QTableWidgetItem(parts.at(i));
        item->setToolTip(parts.at(i));
        grid->setItem(row, i, item);
    }
}
QString number(const QJsonValue& v, int precision = 2) {
    if (!v.isDouble())
        return QStringLiteral("Unavailable");
    return QLocale(QLocale::English, QLocale::UnitedStates).toString(v.toDouble(), 'f', precision);
}
QStringList strings(const QJsonArray& a) {
    QStringList out;
    for (const auto& v : a)
        out.append(v.toString());
    return out;
}
QLabel* label(QWidget* parent) {
    auto* l = new QLabel(parent);
    l->setWordWrap(true);
    l->setTextFormat(Qt::PlainText);
    l->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return l;
}
QPushButton* button(QBoxLayout* lay, const QString& title, const QString& id = {}) {
    auto* b = new QPushButton(title);
    b->setObjectName(id);
    lay->addWidget(b);
    return b;
}
QJsonValue optional_number(const QString& raw) {
    if (raw.trimmed().isEmpty())
        return QJsonValue(QJsonValue::Null);
    bool ok = false;
    double v = QLocale::c().toDouble(raw, &ok);
    return ok ? QJsonValue(v) : QJsonValue(raw);
}
} // namespace

EquityInvestmentTab::EquityInvestmentTab(QWidget* parent) : QWidget(parent), profile_(ProfilePaths::profile_root()) {
    auto* main = new QVBoxLayout(this);
    auto* top = new QHBoxLayout;
    main->addLayout(top);
    top->addWidget(new QLabel(tr("Investment watchlist")));
    starter_ = new QComboBox;
    starter_->setObjectName("investmentStarterSymbol");
    starter_->setPlaceholderText(tr("Select ticker"));
    starter_->addItems({"BWXT", "GEV", "OKLO", "SMR"});
    top->addWidget(starter_);
    auto* open = button(top, tr("Research"), "investmentOpenSymbol");
    open->setEnabled(starter_->currentIndex() >= 0);
    connect(starter_, &QComboBox::currentIndexChanged, open, [open](int index) { open->setEnabled(index >= 0); });
    connect(open, &QPushButton::clicked, this, [this] { emit research_requested(starter_->currentText()); });
    auto* create = button(top, tr("Add starter watchlist"), "investmentAddWatchlist");
    connect(create, &QPushButton::clicked, this, &EquityInvestmentTab::create_watchlist);
    top->addStretch();
    for (const auto& dest : {QString("chain"), QString("orders")}) {
        auto* b = button(top, dest == "chain" ? tr("Options chain") : tr("Order preview"));
        connect(b, &QPushButton::clicked, this, [this, dest] {
            if (!symbol_.isEmpty())
                EventBus::instance().publish("nav.switch_screen",
                                             {{"screen_id", dest == "chain" ? "options_flow" : "investment_desk"},
                                              {"section", dest},
                                              {"focus", symbol_}});
        });
    }
    auto* fil = new QHBoxLayout;
    main->addLayout(fil);
    filings_ = new QComboBox;
    filings_->setObjectName("investmentFiling");
    fil->addWidget(filings_, 1);
    connect(filings_, &QComboBox::activated, this, [this](int i) {
        remember();
        filing_ = filings_->itemData(i).toString();
        dirty_ = false;
        ++generation_;
        ++edit_revision_;
        save_->setEnabled(false);
        export_->setEnabled(false);
        open_filing_->setEnabled(false);
        debounce_->stop();
        pages_->setEnabled(false);
        request("view");
    });
    auto* refresh = button(fil, tr("Fetch SEC annual filings"));
    connect(refresh, &QPushButton::clicked, this, [this] {
        bool ok = false;
        auto contact = QInputDialog::getText(this, tr("SEC EDGAR fair access"),
                                             tr("Name and contact email sent to SEC for this refresh"),
                                             QLineEdit::Normal, {}, &ok);
        if (ok && !contact.trimmed().isEmpty()) {
            remember();
            request("refresh", {{"contact", contact}});
        }
    });
    open_filing_ = button(fil, tr("Open filing"));
    connect(open_filing_, &QPushButton::clicked, this, [this] {
        QUrl url(report_["document"].toString());
        if (url.scheme() == "https" && url.host() == "www.sec.gov")
            QDesktopServices::openUrl(url);
    });
    source_ = label(this);
    main->addWidget(source_);
    pages_ = new QTabWidget(this);
    pages_->setObjectName("investmentPages");
    main->addWidget(pages_, 1);
    auto* evidence = new QWidget;
    auto* ev = new QVBoxLayout(evidence);
    pages_->addTab(evidence, tr("Filed evidence"));
    facts_ = table(this, {tr("Metric"), tr("Value"), tr("Unit"), tr("Basis"), tr("From"), tr("Through"),
                          tr("Taxonomy / calculation inputs"), tr("Filing accessions")});
    facts_->setObjectName("investmentFacts");
    ev->addWidget(facts_, 2);
    fact_detail_ = label(this);
    ev->addWidget(fact_detail_);
    connect(facts_, &QTableWidget::currentCellChanged, this, [this](int row, int, int, int) {
        if (row < 0 || row >= metric_keys.size())
            return;
        const auto r = report_["metrics"].toObject()[metric_keys.at(row)].toObject();
        fact_detail_->setText(
            r.isEmpty() ? tr("No supported consolidated fact in this filing. An empty value never means zero.")
                        : tr("%1  ·  %2").arg(r["label"].toString(), strings(r["tags"].toArray()).join(", ")));
    });
    event_caption_ = label(this);
    ev->addWidget(event_caption_);
    events_ = table(this, {tr("Project"), tr("Stage"), tr("Evidence date"), tr("Issuer disclosure"), tr("Source")});
    ev->addWidget(events_, 1);
    events_->setWordWrap(true);
    auto* vpg = new QWidget;
    auto* vo = new QVBoxLayout(vpg);
    pages_->addTab(vpg, tr("Scenario valuation"));
    auto* refs = new QHBoxLayout;
    vo->addLayout(refs);
    refs->addWidget(new QLabel(tr("My reference ($)")));
    reference_ = new QLineEdit;
    reference_->setObjectName("investmentPrice");
    reference_->setPlaceholderText(tr("Optional"));
    reference_->setMaximumWidth(125);
    refs->addWidget(reference_);
    hypothetical_ = new QCheckBox(tr("What-if only"));
    hypothetical_->setObjectName("investmentWhatIf");
    hypothetical_->setToolTip(
        tr("Use a hypothetical dollar price with no market timestamp. The memo labels it as an assumption."));
    refs->addWidget(hypothetical_);
    ref_time_ = new QLineEdit;
    ref_time_->setObjectName("investmentPriceTime");
    ref_time_->setPlaceholderText("2026-01-05T16:00:00-05:00");
    refs->addWidget(new QLabel(tr("Quote time (ISO)")));
    refs->addWidget(ref_time_, 1);
    auto* use_quote = button(refs, tr("Copy USD quote"), "investmentCopyQuote");
    use_quote->setToolTip(tr("Copy the displayed USD price with its provider, observation time and status. This never "
                             "requests or submits an order."));
    connect(use_quote, &QPushButton::clicked, this, [this] { emit quote_requested(symbol_); });
    auto* overrides = new QHBoxLayout;
    vo->addLayout(overrides);
    for (const auto& k : QStringList{"revenue", "cash", "debt", "shares"}) {
        overrides->addWidget(new QLabel(tr("%1 override (m)").arg(k)));
        auto* le = new QLineEdit;
        le->setPlaceholderText(tr("Filed"));
        le->setToolTip(tr("Explicit model input in millions. Leave empty to use the filed value."));
        overrides->addWidget(le);
        overrides_.insert(k, le);
        connect(le, &QLineEdit::textEdited, this, [this] { changed(true); });
    }
    const auto manual = [this] {
        if (filling_)
            return;
        ref_source_.clear();
        refresh_reference_label();
        changed(true);
    };
    connect(reference_, &QLineEdit::textEdited, this, manual);
    connect(ref_time_, &QLineEdit::textEdited, this, manual);
    connect(hypothetical_, &QCheckBox::toggled, this, [this, manual] {
        if (filling_)
            return;
        // Do not transfer an assumed price into a dated quote, or vice versa.
        reference_->clear();
        ref_time_->clear();
        manual();
        reference_->setFocus();
    });
    assumptions_ = table(this, {tr("My assumption"), tr("Bear"), tr("Base"), tr("Bull")});
    assumptions_->setObjectName("investmentAssumptions");
    vo->addWidget(assumptions_, 3);
    values_ = table(this, {tr("Case"), tr("USD/share"), tr("To reference %"), tr("Implied growth %"),
                           tr("Raw equity/share"), tr("Coverage")});
    values_->setObjectName("investmentValuations");
    vo->addWidget(values_, 2);
    assumptions_->verticalHeader()->setDefaultSectionSize(29);
    assumptions_->horizontalHeader()->setStretchLastSection(false);
    for (int i = 1; i < 4; ++i)
        assumptions_->horizontalHeader()->setSectionResizeMode(i, QHeaderView::Stretch);
    values_->setColumnWidth(0, 80);
    values_->setColumnWidth(1, 130);
    values_->setColumnWidth(2, 151);
    values_->setColumnWidth(3, 172);
    values_->setColumnWidth(4, 175);
    values_->setMaximumHeight(119);
    values_->setMinimumHeight(113);
    method_ = label(this);
    vo->addWidget(method_);
    auto* model_detail = new QPushButton(tr("How this valuation works"));
    refs->addWidget(model_detail);
    connect(model_detail, &QPushButton::clicked, this,
            [this] { QMessageBox::information(this, tr("Scenario valuation"), method_->toolTip()); });
    auto* jpg = new QWidget;
    auto* jo = new QVBoxLayout(jpg);
    pages_->addTab(jpg, tr("Journal && milestones"));
    auto* fields = new QFormLayout;
    jo->addLayout(fields);
    for (auto spec : {qMakePair(tr("My thesis"), &thesis_), qMakePair(tr("What would invalidate it"), &invalidates_),
                      qMakePair(tr("Next evidence to watch"), &next_)}) {
        auto* edit = new QPlainTextEdit;
        edit->setMaximumHeight(65);
        edit->setTabChangesFocus(true);
        *spec.second = edit;
        fields->addRow(spec.first, edit);
        connect(edit, &QPlainTextEdit::textChanged, this, [this] { changed(false); });
    }
    auto* editrow = new QHBoxLayout;
    jo->addLayout(editrow);
    auto* add = button(editrow, tr("Add milestone"));
    auto* rm = button(editrow, tr("Remove selected"));
    editrow->addStretch();
    notes_ = table(
        this, {tr("Project"), tr("Stage"), tr("Evidence date"), tr("Review date"), tr("Evidence URL"), tr("Notes")},
        true);
    jo->addWidget(notes_, 2);
    connect(add, &QPushButton::clicked, this, [this] {
        new_event();
        changed(false);
    });
    connect(rm, &QPushButton::clicked, this, [this] {
        if (notes_->currentRow() >= 0) {
            notes_->removeRow(notes_->currentRow());
            changed(false);
        }
    });
    connect(notes_, &QTableWidget::cellChanged, this, [this] { changed(false); });
    history_ = table(this, {tr("Revision"), tr("Saved UTC"), tr("Thesis"), tr("Invalidation"), tr("Next evidence")});
    jo->addWidget(history_, 1);
    notes_->setColumnWidth(0, 174);
    notes_->setColumnWidth(1, 238);
    notes_->setColumnWidth(2, 150);
    notes_->setColumnWidth(4, 240);
    history_->setColumnWidth(0, 94);
    history_->setColumnWidth(1, 242);
    history_->setColumnWidth(2, 320);
    history_->setColumnWidth(3, 330);
    auto* footer = new QHBoxLayout;
    main->addLayout(footer);
    status_ = label(this);
    status_->setObjectName("investmentStatus");
    footer->addWidget(status_, 1);
    save_ = button(footer, tr("Save thesis && assumptions"), "investmentSave");
    export_ = button(footer, tr("Export memo…"), "investmentExport");
    auto* reload = button(footer, tr("Reload saved"));
    connect(reload, &QPushButton::clicked, this, [this] {
        if (writing_ || filing_.isEmpty())
            return;
        if (dirty_ &&
            QMessageBox::question(this, tr("Reload saved work"),
                                  tr("Discard your edits to this filing and reload its most recent saved revision?"),
                                  QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
            return;
        drafts_.remove(filing_);
        draft_versions_.remove(filing_);
        dirty_ = false;
        ++generation_;
        ++edit_revision_;
        debounce_->stop();
        pages_->setEnabled(false);
        request("view");
    });
    connect(save_, &QPushButton::clicked, this, [this] { request("save"); });
    connect(export_, &QPushButton::clicked, this, [this] {
        auto path = QFileDialog::getSaveFileName(this, tr("Export research memo"), symbol_ + "-research.md",
                                                 tr("Markdown (*.md)"));
        if (!path.isEmpty()) {
            export_path_ = path;
            request("memo");
        }
    });
    debounce_ = new QTimer(this);
    debounce_->setSingleShot(true);
    debounce_->setInterval(220);
    connect(debounce_, &QTimer::timeout, this, [this] {
        if (!calculating_ && !filing_.isEmpty())
            request("calculate");
    });
    open_filing_->setEnabled(false);
    pages_->setEnabled(false);
    save_->setEnabled(false);
    export_->setEnabled(false);
}

void EquityInvestmentTab::remember() {
    if (dirty_ && !filing_.isEmpty()) {
        drafts_.insert(filing_, plan());
        draft_versions_.insert(filing_, version_);
    }
}
void EquityInvestmentTab::changed(bool calculate) {
    if (filling_ || filing_.isEmpty())
        return;
    dirty_ = true;
    ++edit_revision_;
    status_->setText(tr("Unsaved changes"));
    if (calculate) {
        values_->setRowCount(0);
        debounce_->start();
    }
}
void EquityInvestmentTab::set_symbol(const QString& symbol) {
    // An issuer outside the starter list must not appear to be one of its members.
    starter_->setCurrentIndex(starter_->findText(symbol));
    if (symbol == symbol_)
        return;
    remember();
    symbol_ = symbol;
    filing_.clear();
    report_ = {};
    dirty_ = false;
    ++generation_;
    ++edit_revision_;
    debounce_->stop();
    pages_->setEnabled(false);
    open_filing_->setEnabled(false);
    save_->setEnabled(false);
    export_->setEnabled(false);
    {
        QSignalBlocker b(filings_);
        filings_->clear();
    }
    filling_ = true;
    // Keep a single set of valuation editors. Replacing cell widgets on every
    // filing switch leaves hidden Qt editors alive until deferred deletion.
    assumptions_->hide();
    for (auto* t : {facts_, events_, values_, history_, notes_})
        t->setRowCount(0);
    for (auto* e : {thesis_, invalidates_, next_})
        e->clear();
    fact_detail_->clear();
    event_caption_->clear();
    reference_->clear();
    ref_time_->clear();
    hypothetical_->setChecked(false);
    ref_source_.clear();
    for (auto* e : overrides_)
        e->clear();
    method_->clear();
    filling_ = false;
    source_->setText(tr("SEC EDGAR · %1 · reading saved filings").arg(symbol_));
    request("view");
}

void EquityInvestmentTab::request(const QString& action, QJsonObject extra) {
    if (profile_.isEmpty() || profile_ != ProfilePaths::profile_root()) {
        status_->setText(tr("Reopen Equity Research in the active profile."));
        return;
    }
    const bool read = action == "view" || action == "refresh";
    const bool write = action == "save" || action == "memo";
    if (write && writing_)
        return;
    if (read)
        ++read_request_;
    if (action == "view") {
        save_->setEnabled(false);
        export_->setEnabled(false);
    }
    if (write) {
        writing_ = true;
        save_->setEnabled(false);
        export_->setEnabled(false);
    }
    if (action == "calculate")
        calculating_ = true;
    extra["symbol"] = symbol_;
    extra["action"] = action;
    if (action != "refresh")
        extra["filing"] = filing_;
    if (!read) {
        extra["plan"] = plan();
        extra["version"] = version_;
    }
    const auto sequence = generation_, revision = edit_revision_, reading = read_request_;
    const auto path = export_path_, requested_filing = filing_;
    python::PythonRunner::RunOptions opt;
    opt.credential_allowlist = QStringList{};
    opt.max_output_bytes = 3 * 1024 * 1024;
    opt.timeout_ms = 100000;
    opt.stdin_data = QJsonDocument(extra).toJson(QJsonDocument::Compact);
    if (action != "calculate")
        status_->setText(action == "refresh" ? tr("Requesting public annual filings from SEC…")
                                             : tr("Reading local investment work…"));
    QPointer<EquityInvestmentTab> guard(this);
    python::PythonRunner::instance().run_with_options(
        "investment_research/worker.py", {"--db", QDir(profile_).filePath("research/investments.sqlite")}, opt,
        [guard, action, sequence, revision, reading, read, write, path, requested_filing](python::PythonResult result) {
            if (!guard)
                return;
            auto* self = guard.data();
            if (action == "calculate")
                self->calculating_ = false;
            if (write)
                self->writing_ = false;
            if (self->profile_ != ProfilePaths::profile_root())
                return;
            auto d = QJsonDocument::fromJson(result.output.toUtf8());
            auto data = d.object();
            bool ok = result.success && d.isObject() && !data.contains("research_error");
            if (action == "save" && ok) {
                if (sequence == self->generation_ && revision == self->edit_revision_) {
                    self->drafts_.remove(requested_filing);
                    self->draft_versions_.remove(requested_filing);
                } else if (self->drafts_.contains(requested_filing))
                    self->draft_versions_[requested_filing] = data["version"].toInt();
            }
            if (write) {
                const bool can_write = !self->report_.isEmpty() && self->pages_->isEnabled();
                self->save_->setEnabled(can_write);
                self->export_->setEnabled(can_write);
            }
            if (sequence != self->generation_ || (read && reading != self->read_request_)) {
                if (action == "calculate" && self->dirty_)
                    self->debounce_->start();
                return;
            }
            if (action == "calculate" && revision != self->edit_revision_) {
                self->debounce_->start();
                return;
            }
            if (!ok) {
                auto message = data["research_error"].toString();
                if (message.isEmpty())
                    message = result.error.isEmpty() ? self->tr("Research worker did not return valid evidence.")
                                                     : result.error.left(350);
                self->status_->setText(message);
                return;
            }
            if (action == "memo") {
                const auto bytes = data["memo"].toString().toUtf8();
                QSaveFile f(path);
                self->status_->setText(!bytes.isEmpty() && f.open(QIODevice::WriteOnly) &&
                                               f.write(bytes) == bytes.size() && f.commit()
                                           ? self->tr("Exported research memo.")
                                           : self->tr("Could not write the research memo."));
                return;
            }
            if (action == "calculate") {
                self->display_valuations(data["valuations"].toArray());
                self->status_->setText(self->tr("Unsaved changes · valuation recalculated"));
                return;
            }
            if (action == "save" && revision != self->edit_revision_) {
                self->version_ = data["version"].toInt();
                self->status_->setText(self->tr("Earlier edits saved. Newer changes remain unsaved."));
                return;
            }
            if (read && revision != self->edit_revision_)
                self->remember();
            self->display(data);
        });
}
void EquityInvestmentTab::display(const QJsonObject& d) {
    filling_ = true;
    filing_ = d["filing"].toString();
    report_ = d["report"].toObject();
    version_ = d["version"].toInt();
    const bool present = !report_.isEmpty();
    open_filing_->setEnabled(present);
    pages_->setEnabled(present);
    save_->setEnabled(present && !writing_);
    export_->setEnabled(present && !writing_);
    {
        QSignalBlocker blk(filings_);
        filings_->clear();
        for (auto v : d["filings"].toArray()) {
            auto row = v.toObject();
            filings_->addItem(row["period"].toString() + " · filed " + row["filed"].toString() + " · " +
                                  row["accession"].toString() + " · " + row["id"].toString().left(8),
                              row["id"].toString());
        }
        filings_->setCurrentIndex(filings_->findData(filing_));
    }
    if (!present) {
        source_->setText(tr("SEC EDGAR · %1 · UNAVAILABLE · annual filings").arg(symbol_));
        status_->setText(d["message"].toString());
        filling_ = false;
        return;
    }
    source_->setText(
        tr("HISTORICAL · SEC EDGAR · %1 · %2 filed %3 · period ended %4 · retrieved %5 · market session N/A")
            .arg(report_["name"].toString(), report_["form"].toString(), report_["filed"].toString(),
                 report_["period"].toString(), report_["received"].toString()));
    const auto labels = d["labels"].toObject(), metrics = report_["metrics"].toObject();
    facts_->setRowCount(metric_keys.size());
    for (int i = 0; i < metric_keys.size(); ++i) {
        const auto k = metric_keys[i];
        const auto row = metrics[k].toObject();
        cells(facts_, i,
              {labels[k].toString(), number(row["value"], k == "share_change" ? 2 : 0), row["unit"].toString(),
               row.isEmpty() ? tr("Unavailable") : row["basis"].toString(), row["start"].toString(),
               row["end"].toString(), strings(row["tags"].toArray()).join(", "),
               strings(row["filings"].toArray()).join(", ")});
    }
    facts_->setColumnWidth(0, 228);
    facts_->setColumnWidth(1, 157);
    facts_->setColumnWidth(2, 80);
    facts_->setColumnWidth(3, 121);
    facts_->setColumnWidth(4, 105);
    facts_->setColumnWidth(5, 105);
    facts_->setColumnWidth(6, 270);
    facts_->setColumnWidth(7, 214);
    facts_->setCurrentCell(-1, -1);
    facts_->setCurrentCell(3, 0);
    facts_->scrollToTop();
    for (int i = 0; i < metric_keys.size(); ++i)
        facts_->item(i, 1)->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
    const auto issuer_events = d["events"].toArray();
    events_->setRowCount(issuer_events.size());
    for (int i = 0; i < issuer_events.size(); ++i) {
        auto r = issuer_events[i].toObject();
        cells(events_, i,
              {r["project"].toString(), r["stage"].toString(), r["evidence_date"].toString(), r["note"].toString(),
               r["source"].toString()});
    }
    event_caption_->setText(issuer_events.isEmpty() ? tr("No milestone evidence recorded for this filing. Add a dated "
                                                         "source or a review question in the journal.")
                                                    : tr("ISSUER DISCLOSURES   ·   Evidence dates refer to the filing. "
                                                         "Each project stage requires separate evidence."));
    const auto filing_note = report_["filing_note"].toString();
    if (!filing_note.isEmpty())
        event_caption_->setText(tr("FILING CONTEXT   ·   %1\n%2").arg(filing_note, event_caption_->text()));
    events_->setVisible(!issuer_events.isEmpty());
    events_->setColumnWidth(0, 206);
    events_->setColumnWidth(1, 225);
    events_->setColumnWidth(2, 150);
    events_->setColumnWidth(3, 510);
    events_->setColumnWidth(4, 195);
    for (int i = 0; i < issuer_events.size(); ++i) {
        events_->item(i, 4)->setText(tr("SEC 10-K · Open filing"));
        events_->setRowHeight(i, 78);
    }
    stages_ = d["stages"].toArray();
    specs_ = d["specs"].toObject();
    auto saved = d["plan"].toObject();
    bool draft = drafts_.contains(filing_);
    auto p = draft ? drafts_.value(filing_) : saved;
    if (draft)
        version_ = draft_versions_.value(filing_, version_);
    const auto scenarios = p["scenarios"].toArray();
    assumptions_->setRowCount(keys.size());
    for (int row = 0; row < keys.size(); ++row) {
        auto k = keys[row];
        auto spec = specs_[k].toArray();
        if (spec.size() < 3)
            continue;
        assumptions_->setItem(row, 0, new QTableWidgetItem(spec[0].toString()));
        for (int col = 0; col < 3; ++col) {
            auto* spin = qobject_cast<QDoubleSpinBox*>(assumptions_->cellWidget(row, col + 1));
            if (!spin) {
                spin = new QDoubleSpinBox;
                assumptions_->setCellWidget(row, col + 1, spin);
                connect(spin, &QDoubleSpinBox::valueChanged, this, [this] { changed(true); });
            }
            const QSignalBlocker block(spin);
            spin->setKeyboardTracking(false);
            spin->setDecimals(k == "delay" ? 0 : 2);
            spin->setRange(spec[1].toDouble(), spec[2].toDouble());
            if (col == 1 && k == "growth")
                spin->setObjectName("investmentBaseGrowth");
            spin->setAccessibleName(cases[col] + " " + spec[0].toString());
            spin->setValue(scenarios.at(col).toObject()[k].toDouble());
        }
    }
    assumptions_->show();
    assumptions_->setColumnWidth(0, 360);
    for (auto i = overrides_.begin(); i != overrides_.end(); ++i) {
        auto val = p["overrides"].toObject()[i.key()];
        i.value()->setText(val.isDouble() ? QString::number(val.toDouble(), 'g', 14) : val.toString());
    }
    reference_->setText(p["reference"].isDouble() ? QString::number(p["reference"].toDouble(), 'g', 14)
                                                  : p["reference"].toString());
    ref_time_->setText(p["reference_asof"].toString());
    hypothetical_->setChecked(p["reference_basis"].toString() == "WHAT_IF");
    ref_source_ = p["reference_source"].toString();
    refresh_reference_label();
    method_->setToolTip(d["method"].toString() +
                        tr("\n\nImplied growth solves for the revenue growth that matches your dated reference, "
                           "holding the other assumptions fixed. Unavailable when no solution falls within −90% to "
                           "200% or cash margin does not exceed capital spending. Consensus estimates unavailable."));
    thesis_->setPlainText(p["thesis"].toString());
    invalidates_->setPlainText(p["invalidates"].toString());
    next_->setPlainText(p["next_evidence"].toString());
    notes_->setRowCount(0);
    for (auto ev : p["milestones"].toArray())
        new_event(ev.toObject());
    const auto hist = d["history"].toArray();
    history_->setRowCount(hist.size());
    for (int i = 0; i < hist.size(); ++i) {
        auto r = hist[i].toObject();
        cells(history_, i,
              {QString::number(r["version"].toInt()), r["saved"].toString(), r["thesis"].toString(),
               r["invalidates"].toString(), r["next_evidence"].toString()});
    }
    dirty_ = draft;
    filling_ = false;
    if (draft) {
        values_->setRowCount(0);
        debounce_->start();
    } else
        display_valuations(d["valuations"].toArray());
    status_->setText(draft      ? tr("Restored unsaved draft")
                     : version_ ? tr("Saved revision %1").arg(version_)
                                : tr("Illustrative cases · user thesis unwritten · consensus estimates unavailable"));
}
void EquityInvestmentTab::refresh_reference_label() {
    const bool assumed = hypothetical_->isChecked();
    ref_time_->setEnabled(!assumed);
    ref_time_->setPlaceholderText(assumed ? tr("No market observation") : tr("YYYY-MM-DDThh:mm:ssZ"));
    const auto source = assumed ? tr("HYPOTHETICAL price · No market observation")
                        : ref_source_.isEmpty()
                            ? tr("Manual reference · Enter a dated price to solve for implied growth")
                            : tr("Copied reference · %1").arg(ref_source_);
    method_->setText(source + tr(" · Forecasts and overrides are assumptions."));
}

void EquityInvestmentTab::apply_reference(double price, const QString& observed, const QString& source) {
    if (price <= 0 || observed.isEmpty() || source.isEmpty()) {
        status_->setText(tr("No matching, timestamped USD research quote. Existing inputs are unchanged."));
        return;
    }
    const QSignalBlocker block(hypothetical_);
    hypothetical_->setChecked(false);
    reference_->setText(QString::number(price, 'g', 14));
    ref_time_->setText(observed);
    ref_source_ = source;
    refresh_reference_label();
    changed(true);
}

void EquityInvestmentTab::display_valuations(const QJsonArray& rows) {
    values_->setRowCount(rows.size());
    for (int i = 0; i < rows.size(); ++i) {
        auto r = rows[i].toObject();
        auto reason = r["reason"].toString();
        cells(values_, i,
              {r["case"].toString(), number(r["value"]), number(r["upside"]), number(r["implied_growth"]),
               number(r["residual"]), reason.isEmpty() ? tr("Model estimate") : reason});
        for (int col = 1; col < 5; ++col)
            values_->item(i, col)->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        if (r["upside"].isDouble() && r["upside"].toDouble() != 0)
            values_->item(i, 2)->setForeground(
                QColor(r["upside"].toDouble() < 0 ? ui::colors::NEGATIVE() : ui::colors::POSITIVE()));
        if (r["residual"].toDouble() < 0)
            values_->item(i, 4)->setForeground(QColor(ui::colors::NEGATIVE()));
    }
}
void EquityInvestmentTab::new_event(const QJsonObject& r) {
    const int i = notes_->rowCount();
    notes_->insertRow(i);
    for (int c = 0; c < event_keys.size(); ++c) {
        const auto k = event_keys[c];
        if (k == "stage") {
            auto* sel = new QComboBox;
            sel->addItems(strings(stages_));
            sel->setCurrentText(r[k].toString());
            notes_->setCellWidget(i, c, sel);
            connect(sel, &QComboBox::currentIndexChanged, this, [this] { changed(false); });
        } else
            notes_->setItem(i, c, new QTableWidgetItem(r[k].toString()));
    }
}
QJsonObject EquityInvestmentTab::plan() const {
    QJsonArray a;
    for (int c = 0; c < 3; ++c) {
        QJsonObject row;
        for (int i = 0; i < keys.size(); ++i)
            if (auto* spin = qobject_cast<QDoubleSpinBox*>(assumptions_->cellWidget(i, c + 1)))
                row[keys[i]] = spin->value();
        a.append(row);
    }
    QJsonObject o;
    for (auto i = overrides_.begin(); i != overrides_.end(); ++i)
        if (!i.value()->text().trimmed().isEmpty())
            o[i.key()] = optional_number(i.value()->text());
    QJsonArray ms;
    for (int i = 0; i < notes_->rowCount(); ++i) {
        QJsonObject row;
        for (int c = 0; c < event_keys.size(); ++c) {
            if (c == 1) {
                auto* sel = qobject_cast<QComboBox*>(notes_->cellWidget(i, c));
                if (sel)
                    row["stage"] = sel->currentText();
            } else if (notes_->item(i, c))
                row[event_keys[c]] = notes_->item(i, c)->text();
        }
        ms.append(row);
    }
    return {{"scenarios", a},
            {"overrides", o},
            {"thesis", thesis_->toPlainText()},
            {"invalidates", invalidates_->toPlainText()},
            {"next_evidence", next_->toPlainText()},
            {"milestones", ms},
            {"reference", optional_number(reference_->text())},
            {"reference_asof", ref_time_->text()},
            {"reference_basis", hypothetical_->isChecked() ? "WHAT_IF"
                                : ref_source_.isEmpty()    ? "MANUAL"
                                                           : "SCREEN"},
            {"reference_source", ref_source_}};
}
void EquityInvestmentTab::create_watchlist() {
    auto& repo = WatchlistRepository::instance();
    auto lists = repo.list_all();
    if (lists.is_err()) {
        status_->setText(tr("Unable to read the active profile’s watchlists."));
        return;
    }
    QString id;
    const QString name = QStringLiteral("Nuclear investment research");
    for (const auto& l : lists.value())
        if (l.name == name) {
            id = l.id;
            break;
        }
    if (id.isEmpty()) {
        auto result = repo.create(name);
        if (result.is_err()) {
            status_->setText(tr("Could not create watchlist."));
            return;
        }
        id = result.value().id;
    }
    for (int i = 0; i < starter_->count(); ++i) {
        if (repo.add_stock(id, starter_->itemText(i)).is_err()) {
            status_->setText(tr("Watchlist incomplete. Retry to add remaining symbols."));
            return;
        }
    }
    EventBus::instance().publish("watchlist.changed");
    status_->setText(tr("BWXT, GEV, OKLO and SMR are in the Nuclear investment research watchlist."));
}
} // namespace fincept::screens
