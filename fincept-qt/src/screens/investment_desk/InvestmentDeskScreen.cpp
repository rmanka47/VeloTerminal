#include "screens/investment_desk/InvestmentDeskScreen.h"

#include "core/events/EventBus.h"
#include "core/profile/ProfilePaths.h"
#include "python/PythonRunner.h"
#include "screens/investment_desk/DeskWidgets.h"
#include "screens/investment_desk/ReplayReview.h"
#include "trading/AccountManager.h"
#include "trading/ActionCenter.h"
#include "ui/theme/Theme.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QJsonDocument>
#include <QLineEdit>
#include <QPointer>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTabWidget>
#include <QTimer>
#include <QUuid>

namespace fincept::screens {

InvestmentDeskScreen::InvestmentDeskScreen(QWidget* parent) : QWidget(parent), profile_(ProfilePaths::profile_root()) {
    setObjectName("investmentDesk");
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 6, 8, 6);
    layout->setSpacing(5);
    auto* top = desk::toolbar(layout);
    auto* title = desk::label(tr("Investment Desk"), this);
    auto font = title->font();
    font.setBold(true);
    title->setFont(font);
    top->addWidget(title);
    for (const auto& link : {std::pair{tr("Company research"), QStringLiteral("equity_research")},
                             std::pair{tr("US option chain"), QStringLiteral("options_flow")}}) {
        auto* button = new QPushButton(link.first, this);
        top->addWidget(button);
        connect(button, &QPushButton::clicked, this, [this, screen = link.second] {
            auto ticker = symbol_->currentText().trimmed().toUpper();
            // An OCC contract identifier and its underlying have different routes.
            if (ticker.contains(QRegularExpression(QStringLiteral("[0-9]{6}[CP][0-9]{8}$"))))
                ticker.chop(15);
            EventBus::instance().publish(
                "nav.switch_screen",
                {{"screen_id", screen},
                 {"symbol", ticker},
                 {"section", screen == "options_flow" ? QStringLiteral("chain") : QStringLiteral("thesis")},
                 {"focus", ticker}});
        });
    }
    pages_ = new QTabWidget(this);
    pages_->setObjectName("deskPages");
    pages_->addTab(desk::scroll(replay_page()), tr("Options replay"));
    pages_->addTab(desk::scroll(order_page()), tr("Order and risk"));
    pages_->addTab(desk::scroll(journal_page()), tr("Trade journal"));
    layout->addWidget(pages_, 1);
    status_ = desk::label({}, this, "deskStatus");
    layout->addWidget(status_);
    auto* environment = desk::label({}, this, "deskEnvironment");
    environment->setWordWrap(false);
    environment->setFont(font);
    top->addWidget(environment);
    auto* lock = desk::button(tr("Disarm LIVE"), "deskLockLive", this);
    lock->setToolTip(
        tr("Revoke local approval during preflight. This cannot recall an order already sent to the broker."));
    top->addWidget(lock);
    const auto banner = [this, environment, lock] {
        const bool replay = pages_->currentIndex() == 0;
        const bool real = !replay && mode() == "LIVE";
        environment->setText(replay ? tr("BACKTEST  ·  No routing")
                             : real ? tr("LIVE ACCOUNT  ·  Real money")
                                    : tr("PAPER  ·  Simulated funds"));
        const auto color = real ? ui::colors::DANGER() : replay ? ui::colors::INFO() : ui::colors::CYAN();
        environment->setStyleSheet(QStringLiteral("color: %1; border: 1px solid %1; padding: 3px 8px;").arg(color));
        lock->setVisible(real && pages_->currentIndex() == 1);
    };
    connect(mode_, &QComboBox::currentIndexChanged, this, banner);
    connect(pages_, &QTabWidget::currentChanged, this, banner);
    banner();
    // Keep a disarm action outside the busy pages during the pre-submit checks.
    connect(lock, &QPushButton::clicked, this, [this] {
        if (mode() != "LIVE")
            return;
        ++context_generation_;
        disarm();
        reveal_power_->setChecked(false);
        session_id_ = QUuid::createUuid().toString(QUuid::WithoutBraces);
        account_state_->setText(tr("LIVE · Disarmed. Reconcile to check any orders already transmitted."));
        status_->setText(tr("Local approval revoked. Standing orders remain at the broker."));
        update_controls();
    });
    connect(pages_, &QTabWidget::currentChanged, this, [this] {
        ++context_generation_;
        disarm();
        refresh_page();
    });
    auto& am = trading::AccountManager::instance();
    const auto changed = [this](const QString& id) {
        if (mode() == "LIVE" && scope_id() == id)
            change_scope();
        refresh_accounts();
    };
    connect(&am, &trading::AccountManager::account_added, this, [this] { refresh_accounts(); });
    connect(&am, &trading::AccountManager::account_removed, this, changed);
    connect(&am, &trading::AccountManager::account_updated, this, changed);
    connect(&am, &trading::AccountManager::credentials_changed, this, changed);
    connect(&am, &trading::AccountManager::connection_state_changed, this,
            [changed](const QString& id, trading::ConnectionState) { changed(id); });
    auto& center = trading::ActionCenter::instance();
    connect(&center, &trading::ActionCenter::kill_switch_started, this, [this] {
        if (mode() != "LIVE")
            return;
        ++context_generation_;
        disarm();
        session_id_ = QUuid::createUuid().toString(QUuid::WithoutBraces);
        update_controls();
        status_->setText(
            tr("Emergency stop · Verify working orders and positions at the broker. Reconcile before arming again."));
    });
    auto* clock = new QTimer(this);
    connect(clock, &QTimer::timeout, this, &InvestmentDeskScreen::update_freshness);
    clock->start(1000);
    refresh_accounts();
    session_id_ = QUuid::createUuid().toString(QUuid::WithoutBraces);
    refresh_page();
}

InvestmentDeskScreen::~InvestmentDeskScreen() {
    revoke_approval();
}

void InvestmentDeskScreen::hideEvent(QHideEvent* event) {
    QWidget::hideEvent(event);
    // An obscured live ticket must not remain armed between visits to the desk.
    if (mode() == "LIVE") {
        ++context_generation_;
        session_id_ = QUuid::createUuid().toString(QUuid::WithoutBraces);
        disarm();
        reveal_power_->setChecked(false);
        account_state_->setText(
            tr("LIVE · Reconcile after returning to the desk. Check outstanding orders at the broker."));
        update_controls();
    }
}

void InvestmentDeskScreen::revoke_approval() {
    if (!approval_path_.isEmpty()) {
        QFile::remove(approval_path_);
        approval_path_.clear();
    }
}

bool InvestmentDeskScreen::approve_preview(const QString& preview_id) {
    // No account identifier or credential is stored in this one-use permit.
    // Revoke it if connectivity changes during the worker's final broker checks.
    static const QRegularExpression valid(QStringLiteral("^P[0-9a-f]{32}$"));
    if (!valid.match(preview_id).hasMatch() || session_id_.isEmpty())
        return false;
    revoke_approval();
    const auto path = QDir(profile_).filePath("investment_desk/approval-" + preview_id);
    QSaveFile permit(path);
    const auto content = session_id_.toUtf8();
    if (!permit.open(QIODevice::WriteOnly) || permit.write(content) != content.size() || !permit.commit())
        return false;
    approval_path_ = path;
    return true;
}

bool InvestmentDeskScreen::open_section(const QString& section, const QString& focus) {
    const QStringList keys{"replay", "orders", "journal"};
    const bool training = section == "paper_order";
    const int index = training ? 1 : keys.indexOf(section.toLower());
    if (training)
        mode_->setCurrentIndex(mode_->findData("PAPER"));
    if (index < 0)
        return false;
    if (!focus.trimmed().isEmpty() && index == 1) {
        // A link supplies only an identifier, even when reopening the same contract.
        // Discard any in-flight quote or preview belonging to the prior ticket.
        ++context_generation_;
        disarm();
        reveal_power_->setChecked(false);
        symbol_->setCurrentText(focus.trimmed().toUpper());
        limit_->setValue(0);
        quantity_->setValue(1);
        side_->setCurrentIndex(0);
        symbol_->setFocus();
    }
    if (pages_->currentIndex() != index)
        pages_->setCurrentIndex(index);
    else
        refresh_page();
    return true;
}

QString InvestmentDeskScreen::mode() const {
    return mode_->currentData().toString();
}
QString InvestmentDeskScreen::scope_id() const {
    return mode() == "LIVE" ? broker_accounts_->currentData().toString() : QString{};
}

void InvestmentDeskScreen::refresh_page() {
    if (busy_) {
        refresh_after_ = true;
        return;
    }
    if (pages_->currentIndex() == 0)
        request("replay_runs");
    else if (pages_->currentIndex() == 1)
        request("exec_state");
    else
        start_journal();
}

void InvestmentDeskScreen::request(const QString& action, QJsonObject args) {
    if (profile_.isEmpty() || profile_ != ProfilePaths::profile_root()) {
        disarm();
        status_->setText(tr("Reopen the desk in the active Velo profile."));
        return;
    }
    if (busy_) {
        status_->setText(tr("The current request is still running."));
        return;
    }
    if (action.startsWith("exec_") || action.startsWith("journal_")) {
        args["mode"] = mode();
        if (mode() == "LIVE") {
            args["scope_account_id"] = scope_id();
            args["session_id"] = session_id_;
            if (action == "exec_preview" || action == "exec_submit") {
                if (!arm_->isChecked() || !reconciled_ || trading::ActionCenter::instance().kill_switch_running()) {
                    status_->setText(tr("Reconcile the live account and arm orders for this session."));
                    return;
                }
                args["operator_armed"] = true;
            }
            static const QStringList remote{"exec_quote", "exec_preview", "exec_submit", "exec_cancel",
                                            "exec_reconcile"};
            QString message;
            if (remote.contains(action) && !live_broker(args, message)) {
                disarm();
                status_->setText(message);
                return;
            }
            if (action == "exec_submit" &&
                (!args["confirmed"].toBool() || !approve_preview(args["preview_id"].toString()))) {
                disarm();
                update_controls();
                status_->setText(tr("Live approval could not be recorded. No order was sent."));
                return;
            }
        }
    }
    busy_ = true;
    pages_->setEnabled(false);
    status_->setText(tr("Working · %1").arg(action));
    const auto revision = context_generation_;
    python::PythonRunner::RunOptions options;
    options.credential_allowlist = QStringList{};
    options.expect_json = false;
    options.stream_stdout = false;
    options.timeout_ms = action.startsWith("replay_") ? 180000 : 65000;
    options.max_output_bytes = 24 * 1024 * 1024;
    options.stdin_data = QJsonDocument(QJsonObject{{"action", action}, {"args", args}}).toJson(QJsonDocument::Compact);
    python::PythonRunner::instance().run_with_options(
        "investment_desk/worker.py", {"--db", QDir(profile_).filePath("investment_desk/desk.sqlite")}, options,
        [guard = QPointer<InvestmentDeskScreen>(this), action, revision](python::PythonResult result) {
            if (!guard)
                return;
            auto* s = guard.data();
            if (action == "exec_submit")
                s->revoke_approval();
            s->busy_ = false;
            s->pages_->setEnabled(true);
            if (s->profile_ != ProfilePaths::profile_root()) {
                s->disarm();
                s->setEnabled(false);
                s->status_->setText(tr("Profile changed. Reopen this workspace."));
                return;
            }
            if (s->context_generation_ == revision) {
                const auto doc = QJsonDocument::fromJson(result.output.toUtf8());
                if (result.success && doc.isObject() && !doc.object().contains("error")) {
                    s->status_->clear();
                    s->accept(action, doc.object());
                } else {
                    if (action.startsWith("exec_")) {
                        s->clear_ticket();
                        if (action == "exec_quote") {
                            s->reviewed_quote_ = false;
                            s->reviewed_market_ = {};
                            s->quote_state_->setText(tr("Quote unavailable. Refresh the quote before previewing."));
                        }
                        if (s->mode() == "LIVE" || action == "exec_reconcile")
                            s->disarm();
                    }
                    const auto reason = doc.object()["error"].toString().left(500);
                    s->status_->setText(reason.isEmpty()
                                            ? tr("The request failed. Reconcile the session before retrying an order.")
                                            : reason);
                    if (action == "exec_submit" || action == "exec_cancel" || action == "exec_reconcile") {
                        // Keep the broker's reason visible instead of immediately overwriting
                        // it with the result of another automatic request.
                        s->disarm();
                        s->account_state_->setText(
                            s->mode() + tr(" · STALE · Reconcile to verify the current order and account state."));
                    }
                }
            }
            s->update_controls();
            if (s->refresh_after_) {
                s->refresh_after_ = false;
                s->refresh_page();
            }
        });
}

void InvestmentDeskScreen::accept(const QString& action, const QJsonObject& data) {
    if (action.startsWith("replay_"))
        accept_replay(action, data);
    else if (action.startsWith("exec_"))
        accept_execution(action, data);
    else
        accept_journal(action, data);
}

QWidget* InvestmentDeskScreen::replay_page() {
    auto* p = new QWidget;
    auto* layout = new QVBoxLayout(p);
    replay_evidence_ = desk::label(tr("BACKTEST · Select the labeled fixture or import a timestamped SPY dataset."), p,
                                   "replayEvidence");
    layout->addWidget(replay_evidence_);
    auto* row = desk::toolbar(layout);
    auto* fixture = desk::button(tr("Run SPY fixture"), "replayFixture", p);
    auto* load = desk::button(tr("Import SPY session…"), "replayImport", p);
    runs_ = new QComboBox(p);
    runs_->setObjectName("replayRuns");
    runs_->setAccessibleName(tr("Saved replay runs"));
    run_open_ = desk::button(tr("Open saved run"), "replayOpen", p);
    run_export_ = desk::button(tr("Export decisions…"), "replayExport", p);
    row->addWidget(fixture);
    row->addWidget(load);
    row->addWidget(runs_);
    row->addWidget(run_open_);
    row->addWidget(run_export_);
    replay_handoff_ = desk::button(tr("Export engine request…"), "replayEngineRequest", p);
    replay_handoff_->setToolTip(tr("Save the exact inputs and parameters locally for an independent engine adapter. "
                                   "This file can include licensed data. No request is sent to QORE."));
    replay_handoff_->setEnabled(false);
    row->addWidget(replay_handoff_);
    runs_->setMinimumContentsLength(30);
    runs_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    runs_->setMaximumWidth(370);
    layout->addWidget(desk::label(
        tr("Compare the same SPY setup with and without its unusual-flow filter. A buy pays the ask plus slippage. A "
           "sale receives the bid less slippage. Displayed size limits fills. IV is annualized volatility implied by "
           "the option price. Delta measures the price change per $1 underlying move, gamma the change in delta, theta "
           "time decay, and vega sensitivity to volatility (provider units)."),
        p));
    replay_tabs_ = new QTabWidget(p);
    replay_tabs_->setObjectName("replayTabs");
    replay_tabs_->setUsesScrollButtons(true);
    const auto tab = [&](const QString& title, const char* id) {
        auto* t = desk::table(id, p);
        replay_tabs_->addTab(t, title);
        return t;
    };
    review_timeline_ = new ReplayReview(p);
    replay_summary_ = review_timeline_->summary();
    replay_tabs_->addTab(review_timeline_, tr("Comparison"));
    replay_trades_ = tab(tr("Executions"), "replayTrades");
    replay_skips_ = tab(tr("Skipped decisions"), "replaySkips");
    replay_costs_ = tab(tr("Higher costs"), "replayCosts");
    replay_details_ = tab(tr("Protocol and coverage"), "replayDetails");
    replay_unresolved_ = tab(tr("Unresolved positions"), "replayUnresolved");
    layout->addWidget(replay_tabs_, 1);
    replay_tabs_->setEnabled(false);
    for (auto* table : {replay_trades_, replay_skips_, replay_unresolved_}) {
        connect(table, &QTableWidget::cellDoubleClicked, this, [this, table](int row, int) {
            auto* cell = table->item(row, 0);
            if (!cell)
                return;
            const auto event = cell->data(Qt::UserRole).toJsonObject();
            review_timeline_->select_decision(event["split"].toString(), event["decision_at"].toString());
            replay_tabs_->setCurrentWidget(review_timeline_);
        });
    }
    connect(replay_handoff_, &QPushButton::clicked, this, [this] {
        if (run_id_.isEmpty())
            return;
        const auto path =
            QFileDialog::getSaveFileName(this, tr("Save research engine inputs locally · Includes the input dataset"),
                                         "Velo-replay-request.json", tr("Engine request (*.json)"));
        if (!path.isEmpty())
            request("replay_export_request", {{"run_id", run_id_}, {"path", path}});
    });
    connect(fixture, &QPushButton::clicked, this, [this] { request("replay_fixture"); });
    connect(load, &QPushButton::clicked, this, [this] {
        auto path = QFileDialog::getOpenFileName(this, tr("Import a licensed or locally generated SPY replay dataset"),
                                                 {}, tr("Replay dataset (*.json)"));
        if (!path.isEmpty())
            request("replay_import", {{"path", path}});
    });
    connect(run_open_, &QPushButton::clicked, this, [this] {
        if (runs_->currentIndex() >= 0)
            request("replay_open", {{"run_id", runs_->currentData().toString()}});
    });
    connect(run_export_, &QPushButton::clicked, this, [this] {
        const auto path = QFileDialog::getSaveFileName(this, tr("Export all replay decisions"), "Velo-BACKTEST-SPY.csv",
                                                       tr("CSV (*.csv)"));
        if (!path.isEmpty())
            request("replay_export", {{"run_id", run_id_}, {"path", path}});
    });
    run_open_->setEnabled(false);
    run_export_->setEnabled(false);
    return p;
}

void InvestmentDeskScreen::accept_replay(const QString& action, const QJsonObject& d) {
    if (action == "replay_export_request") {
        status_->setText(tr("Saved the versioned input and rules locally. Check your data license before sharing."));
        return;
    }
    if (action == "replay_export") {
        status_->setText(tr("Exported the BACKTEST decision log."));
        return;
    }
    if (action == "replay_runs") {
        runs_->clear();
        for (const auto& v : d["runs"].toArray()) {
            const auto r = v.toObject();
            const auto id = r["run_id"].toString();
            runs_->addItem(r["data_class"].toString() + " · " + id.left(10) + " · " + r["source"].toString(), id);
        }
        const int current = runs_->findData(run_id_);
        if (current >= 0)
            runs_->setCurrentIndex(current);
        run_open_->setEnabled(runs_->count() > 0);
        return;
    }
    run_id_ = d["run_id"].toString();
    run_export_->setEnabled(!run_id_.isEmpty());
    replay_handoff_->setEnabled(!run_id_.isEmpty());
    replay_tabs_->setEnabled(true);
    replay_tabs_->setCurrentWidget(review_timeline_);
    if (runs_->findData(run_id_) < 0 && !run_id_.isEmpty()) {
        runs_->insertItem(0, d["data_class"].toString() + " · " + run_id_.left(10) + " · " + d["source"].toString(),
                          run_id_);
        run_open_->setEnabled(true);
    }
    runs_->setCurrentIndex(runs_->findData(run_id_));
    const auto split = d["split"].toObject();
    const auto gap = d["comparison"].toObject()["heldout_filtered_minus_baseline_realized_usd"];
    const auto delta = gap.isDouble() ? QString::number(gap.toDouble(), 'f', 2) + " USD" : tr("Unavailable");
    replay_evidence_->setText(
        tr("BACKTEST   ·   %1   ·   %2   ·   Saved %3\nTest from %4   ·   Filter minus baseline %5    /    %6")
            .arg(desk::display(d["data_class"]), desk::display(d["source"]), desk::display(d["recorded_at"]),
                 desk::display(split["holdout_start"]), delta, desk::display(d["verdict"])));
    const auto report = [&](QTableWidget* table, const QJsonArray& rows) {
        desk::fill(
            table, rows,
            {"variant", "split", "trades", "skipped", "unresolved", "net_pnl", "net_return_pct", "drawdown_usd"});
        table->setHorizontalHeaderLabels({tr("Setup"), tr("Split"), tr("Trades"), tr("Skipped"), tr("Unresolved"),
                                          tr("Net P/L ($)"), tr("Return (%)"), tr("Drawdown ($)")});
        table->horizontalHeader()->setStretchLastSection(true);
        table->horizontalHeader()->setMinimumSectionSize(104);
        table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        table->clearSelection();
        for (int i = 0; i < table->rowCount(); ++i) {
            auto* name = table->item(i, 0);
            name->setText(name->text() == "baseline" ? tr("Baseline") : tr("Flow filter"));
            auto* split_cell = table->item(i, 1);
            split_cell->setText(split_cell->text() == "train" ? tr("Training") : tr("Held-out test"));
            for (int col : {5, 6, 7}) {
                auto* item = table->item(i, col);
                bool ok = false;
                const auto n = item->text().toDouble(&ok);
                if (ok)
                    item->setText(QString::number(n, 'f', col == 6 ? 3 : 2));
                if (ok && n != 0)
                    item->setForeground(QColor(col == 7 || n < 0 ? ui::colors::NEGATIVE() : ui::colors::POSITIVE()));
            }
        }
    };
    report(replay_summary_, d["summary"].toArray());
    report(replay_costs_, d["sensitivity"].toArray());
    review_timeline_->load(d);
    desk::fill(replay_trades_, d["trades"].toArray(),
               {"variant", "split", "decision_at", "contract", "entry_price", "exit_price", "net_pnl",
                "commissions_usd", "slippage_usd", "spread_cost_vs_mid_usd"},
               true);
    desk::fill(replay_skips_, d["skipped"].toArray(), {"variant", "split", "decision_at", "reason"}, true);
    desk::fill(replay_unresolved_, d["unresolved"].toArray(), {"variant", "split", "decision_at", "contract", "reason"},
               true);
    for (auto* grid : {replay_trades_, replay_skips_, replay_unresolved_}) {
        for (int c = 0; c < grid->columnCount(); ++c) {
            const auto title = grid->horizontalHeaderItem(c)->text();
            int size = std::max(100, grid->fontMetrics().horizontalAdvance(title) + 28);
            if (title.contains(" at") || title == "contract" || title == "planned exit at")
                size = std::max(size, 192);
            if (title == "reason")
                size = 310;
            grid->setColumnWidth(c, size);
        }
        grid->setToolTip(tr(
            "Double-click a row to inspect its decision time and costs. The complete history is in Export decisions."));
    }
    for (int r = 0; r < replay_trades_->rowCount(); ++r) {
        auto* pl = replay_trades_->item(r, 6);
        const auto n = pl->text().toDouble();
        if (n != 0)
            pl->setForeground(QColor(n < 0 ? ui::colors::NEGATIVE() : ui::colors::POSITIVE()));
        pl->setText(QString::number(n, 'f', 2));
    }
    QJsonArray evidence;
    for (const auto& key : {"run_id", "data_version", "source", "data_class", "setup", "parameters", "split",
                            "coverage", "comparison", "flow_definition", "assumptions", "verdict"}) {
        const auto value = d.value(key);
        if (value.isObject()) {
            const auto obj = value.toObject();
            for (auto it = obj.begin(); it != obj.end(); ++it)
                evidence.append(
                    QJsonObject{{"field", QString::fromLatin1(key) + " · " + it.key()}, {"value", it.value()}});
        } else if (value.isArray()) {
            int n = 0;
            for (const auto entry : value.toArray()) {
                if (++n > 300)
                    break;
                evidence.append(
                    QJsonObject{{"field", QString::fromLatin1(key) + " " + QString::number(n)}, {"value", entry}});
            }
        } else
            evidence.append(QJsonObject{{"field", QString::fromLatin1(key)}, {"value", value}});
    }
    desk::fill(replay_details_, evidence, {"field", "value"});
    replay_details_->setColumnWidth(0, 475);
    replay_details_->setColumnWidth(1, 760);
    replay_details_->setWordWrap(true);
    replay_details_->horizontalHeader()->setStretchLastSection(true);
    replay_details_->resizeRowsToContents();
    status_->setText(tr("Orders are simulated from quotes. Double-click a decision to inspect it. Higher costs use "
                        "$1.30 and $0.03 slippage per share each way, versus $0.65 and $0.01."));
}
} // namespace fincept::screens
