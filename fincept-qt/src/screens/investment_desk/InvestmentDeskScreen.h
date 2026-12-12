#pragma once

#include "screens/common/ISectionLinked.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;
class QTableWidget;
class QTabWidget;
class QVBoxLayout;

namespace fincept::screens {
class ReplayReview;

class InvestmentDeskScreen : public QWidget, public ISectionLinked {
    Q_OBJECT
  public:
    explicit InvestmentDeskScreen(QWidget* parent = nullptr);
    ~InvestmentDeskScreen() override;
    bool open_section(const QString& section, const QString& focus = {}) override;

  protected:
    void hideEvent(QHideEvent* event) override;

  private:
    QWidget* replay_page();
    QWidget* order_page();
    QWidget* journal_page();
    void request(const QString& action, QJsonObject args = {});
    void refresh_page();
    void accept(const QString& action, const QJsonObject& data);
    void accept_replay(const QString& action, const QJsonObject& data);
    void accept_execution(const QString& action, const QJsonObject& data);
    void accept_journal(const QString& action, const QJsonObject& data);
    void refresh_accounts();
    void change_scope();
    void disarm();
    void revoke_approval();
    bool approve_preview(const QString& preview_id);
    void update_freshness();
    void describe_position();
    void clear_ticket();
    void display_preview();
    void update_controls();
    void prepare_order(bool replace);
    void submit_order();
    void cancel_order();
    QString selected_order() const;
    QString mode() const;
    QString scope_id() const;
    bool live_broker(QJsonObject& args, QString& message) const;
    void review_selection();
    void save_review();
    void start_journal();
    void export_journal();

    QString profile_, session_id_, run_id_, approval_path_;
    QJsonObject reviewed_market_, review_drafts_;
    ReplayReview* review_timeline_;
    QPushButton* replay_handoff_;
    QWidget* payoff_page_;
    QLabel *payoff_details_, *position_details_;
    QTableWidget* payoff_;
    QPushButton *stop_, *reject_;
    QJsonObject preview_, account_, journal_;
    bool busy_ = false, refresh_after_ = false, reconciled_ = false, reviewed_quote_ = false;
    bool changing_scope_ = false, review_dirty_ = false;
    quint64 context_generation_ = 0;
    QTabWidget *pages_, *replay_tabs_, *order_tabs_;
    QLabel *status_, *replay_evidence_, *account_state_, *quote_state_, *preview_state_, *journal_evidence_;
    QComboBox *runs_, *mode_, *broker_accounts_, *symbol_, *side_, *journal_order_;
    QSpinBox *quantity_, *max_quantity_;
    QDoubleSpinBox *limit_, *max_loss_, *max_notional_;
    QCheckBox *arm_, *disable_, *include_notes_, *reveal_power_;
    QPushButton *run_open_, *run_export_, *preview_order_, *submit_, *cancel_, *replace_, *advance_, *quote_,
        *reconcile_, *save_limits_, *save_review_, *export_review_;
    QTableWidget *replay_summary_, *replay_trades_, *replay_skips_, *replay_costs_, *replay_details_,
        *replay_unresolved_, *orders_, *fills_, *positions_, *audit_, *review_fills_;
    QPlainTextEdit *entry_, *invalidation_, *lesson_;
    QLineEdit *planned_, *actual_;
};

} // namespace fincept::screens
