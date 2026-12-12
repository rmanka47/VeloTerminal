#include "screens/investment_desk/DeskWidgets.h"
#include "screens/investment_desk/InvestmentDeskScreen.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QSignalBlocker>

namespace fincept::screens {

QWidget* InvestmentDeskScreen::journal_page() {
    auto* p = new QWidget;
    auto* layout = new QVBoxLayout(p);
    journal_evidence_ =
        desk::label(tr("Choose an order from this desk to review its execution."), p, "journalEvidence");
    layout->addWidget(journal_evidence_);
    auto* row = desk::toolbar(layout);
    journal_order_ = new QComboBox(p);
    journal_order_->setObjectName("journalOrder");
    journal_order_->setAccessibleName(tr("Order to review"));
    journal_order_->setMinimumContentsLength(50);
    journal_order_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    auto* previous = desk::button(tr("Previous 100"), "journalPrevious", p);
    auto* next = desk::button(tr("Next 100"), "journalNext", p);
    row->addWidget(journal_order_);
    row->addWidget(previous);
    row->addWidget(next);
    auto* form = new QFormLayout;
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    auto edit = [&](const QString& title, const char* id) {
        auto* box = new QPlainTextEdit(p);
        box->setObjectName(id);
        box->setMaximumHeight(76);
        box->setAccessibleName(title);
        form->addRow(title, box);
        return box;
    };
    entry_ = edit(tr("Why I entered"), "journalEntry");
    invalidation_ = edit(tr("What would invalidate it"), "journalInvalidation");
    planned_ = new QLineEdit(p);
    planned_->setObjectName("journalPlannedRisk");
    actual_ = new QLineEdit(p);
    actual_->setObjectName("journalActualRisk");
    planned_->setPlaceholderText(tr("USD · your plan"));
    actual_->setPlaceholderText(tr("USD · your assessment"));
    form->addRow(tr("Planned risk (USD)"), planned_);
    form->addRow(tr("Actual risk (USD)"), actual_);
    lesson_ = edit(tr("What I learned"), "journalLesson");
    layout->addLayout(form);
    auto* actions = desk::toolbar(layout);
    save_review_ = desk::button(tr("Save review"), "journalSave", p);
    export_review_ = desk::button(tr("Export trade log…"), "journalExport", p);
    include_notes_ = new QCheckBox(tr("Include my private notes in export"), p);
    include_notes_->setObjectName("journalIncludeNotes");
    actions->addWidget(save_review_);
    actions->addWidget(export_review_);
    actions->addWidget(include_notes_);
    layout->addWidget(
        desk::label(tr("Fills and costs from the selected ledger. Risk amounts above are your own assessments."), p));
    review_fills_ = desk::table("journalFills", p);
    layout->addWidget(review_fills_, 1);
    const auto changed = [this] { review_dirty_ = true; };
    for (auto* edit : {entry_, invalidation_, lesson_})
        connect(edit, &QPlainTextEdit::textChanged, this, changed);
    connect(planned_, &QLineEdit::textEdited, this, changed);
    connect(actual_, &QLineEdit::textEdited, this, changed);
    connect(journal_order_, &QComboBox::activated, this, [this] { review_selection(); });
    const auto page = [this](int delta) {
        const auto current = journal_["page"].toInt();
        const auto target = current + delta;
        if (target < 0 || target * 100 >= journal_["total"].toInt())
            return;
        if (review_dirty_ &&
            QMessageBox::question(this, tr("Discard unsaved review?"),
                                  tr("Leave this review without saving your changes?"),
                                  QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
            return;
        request("journal_state", {{"page", target}});
    };
    connect(previous, &QPushButton::clicked, this, [page] { page(-1); });
    connect(next, &QPushButton::clicked, this, [page] { page(1); });
    connect(save_review_, &QPushButton::clicked, this, &InvestmentDeskScreen::save_review);
    connect(export_review_, &QPushButton::clicked, this, &InvestmentDeskScreen::export_journal);
    return p;
}

void InvestmentDeskScreen::start_journal() {
    const auto preferred = journal_.take("preferred_order").toString();
    // Returning to a draft for the same ledger must keep the operator's edits.
    if (review_dirty_ && journal_["mode"].toString() == mode()) {
        if (preferred.isEmpty() || preferred == journal_["order"].toObject()["order_id"].toString())
            return;
        if (QMessageBox::question(this, tr("Unsaved review"), tr("Open a different order and discard these edits?"),
                                  QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
            return;
    }
    request("journal_state", preferred.isEmpty() ? QJsonObject{} : QJsonObject{{"order_id", preferred}});
}

void InvestmentDeskScreen::review_selection() {
    const auto id = journal_order_->currentData().toString();
    const auto prior = journal_["order"].toObject()["order_id"].toString();
    if (id == prior)
        return;
    if (review_dirty_ && QMessageBox::question(
                             this, tr("Discard unsaved review?"), tr("Open a different order and discard these edits?"),
                             QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) {
        const QSignalBlocker b(journal_order_);
        journal_order_->setCurrentIndex(journal_order_->findData(prior));
        return;
    }
    request("journal_state", {{"page", journal_["page"]}, {"order_id", id}});
}

void InvestmentDeskScreen::save_review() {
    const auto order = journal_["order"].toObject();
    if (order.isEmpty())
        return;
    request("journal_save", {{"page", journal_["page"]},
                             {"order_id", order["order_id"]},
                             {"entry_reason", entry_->toPlainText()},
                             {"invalidation", invalidation_->toPlainText()},
                             {"lesson", lesson_->toPlainText()},
                             {"planned_risk", planned_->text().trimmed()},
                             {"actual_risk", actual_->text().trimmed()},
                             {"expected_revision", journal_["review"].toObject()["revision"].toInt()}});
}
void InvestmentDeskScreen::export_journal() {
    if (review_dirty_) {
        status_->setText(tr("Save this review before exporting the ledger."));
        return;
    }
    const auto path = QFileDialog::getSaveFileName(this, tr("Export this environment’s complete trade ledger"),
                                                   "Velo-" + mode() + "-trade-log.csv", tr("CSV (*.csv)"));
    if (!path.isEmpty())
        request("journal_export", {{"path", path}, {"include_notes", include_notes_->isChecked()}});
}
void InvestmentDeskScreen::accept_journal(const QString& action, const QJsonObject& data) {
    if (data["mode"].toString() != mode())
        return;
    if (action == "journal_export") {
        include_notes_->setChecked(false);
        status_->setText(tr("Exported %1 %2 order, fill and audit records.").arg(data["rows"].toInt()).arg(mode()));
        return;
    }
    journal_ = data;
    auto order = data["order"].toObject();
    auto review = data["review"].toObject();
    const QSignalBlocker block(journal_order_);
    journal_order_->clear();
    const auto name = [](const QJsonObject& o) {
        return o["symbol"].toString() + " · " + o["side"].toString() + " · " + o["status"].toString() + " · " +
               o["order_id"].toString().left(12);
    };
    for (const auto& v : data["orders"].toArray()) {
        auto o = v.toObject();
        journal_order_->addItem(name(o), o["order_id"].toString());
    }
    auto id = order["order_id"].toString();
    if (!id.isEmpty() && journal_order_->findData(id) < 0)
        journal_order_->addItem(name(order), id);
    journal_order_->setCurrentIndex(journal_order_->findData(id));
    entry_->setPlainText(review["entry_reason"].toString());
    invalidation_->setPlainText(review["invalidation"].toString());
    lesson_->setPlainText(review["lesson"].toString());
    planned_->setText(review["planned_risk"].isDouble() ? desk::display(review["planned_risk"]) : QString{});
    actual_->setText(review["actual_risk"].isDouble() ? desk::display(review["actual_risk"]) : QString{});
    for (QWidget* field : QList<QWidget*>{entry_, invalidation_, lesson_, planned_, actual_, save_review_})
        field->setEnabled(!order.isEmpty());
    journal_evidence_->setText(
        tr("%1 · %2 · %3 orders · page %4\n%5")
            .arg(mode(), data["source"].toString())
            .arg(data["total"].toInt())
            .arg(data["page"].toInt() + 1)
            .arg(order.isEmpty() ? tr("Submit and reconcile an order in this environment to start a review.")
                                 : tr("%1 · %2 · %3 / %4 filled · last update %5")
                                       .arg(order["symbol"].toString(), order["status"].toString(),
                                            desk::display(order["filled_quantity"]), desk::display(order["quantity"]),
                                            desk::display(order["updated_at"]))));
    const auto summary = data["summary"].toObject();
    if (!order.isEmpty()) {
        auto money = [&summary](const QString& key) {
            return summary[key].isDouble() ? "$" + QString::number(summary[key].toDouble(), 'f', 2) : tr("Unavailable");
        };
        journal_evidence_->setText(
            journal_evidence_->text() +
            tr("\nAt preview · %1 · %2 · %3 · %4 · Max incremental loss %5"
               "\nAverage fill %6    Estimated fees %7    Recorded fees %8    Net cash flow %9 (excludes position "
               "value)")
                .arg(desk::display(summary["quote_source"]), desk::display(summary["quote_status"]),
                     desk::display(summary["quoted_at"]), desk::display(summary["session"]), money("reviewed_max_loss"),
                     money("average_fill"), money("estimated_fees"), money("actual_fees"), money("net_cash_flow")));
    }
    desk::fill(review_fills_, data["fills"].toArray(), {"as_of", "quantity", "price", "fee"});
    review_fills_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    review_fills_->setHorizontalHeaderLabels({tr("Fill time (UTC)"), tr("Units"), tr("Fill price ($)"), tr("Fee ($)")});
    review_dirty_ = false;
    export_review_->setEnabled(!order.isEmpty());
    if (action == "journal_save")
        review_drafts_.remove(id);
    if (review_drafts_.contains(id)) {
        const auto draft = review_drafts_.take(id).toObject();
        if (draft["revision"].toInt() == review["revision"].toInt()) {
            entry_->setPlainText(draft["entry_reason"].toString());
            invalidation_->setPlainText(draft["invalidation"].toString());
            lesson_->setPlainText(draft["lesson"].toString());
            planned_->setText(draft["planned_risk"].toString());
            actual_->setText(draft["actual_risk"].toString());
            review_dirty_ = true;
            status_->setText(tr("Restored unsaved review for this order."));
        } else {
            review_drafts_[id] = draft;
            status_->setText(tr("A newer revision was saved elsewhere. Showing the saved review."));
        }
    }
    if (action == "journal_save")
        status_->setText(tr("Saved %1 trade review.").arg(mode()));
}

} // namespace fincept::screens
