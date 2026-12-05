#pragma once
#include <QJsonObject>
#include <QPointer>
#include <QWidget>
class QCheckBox;
class QComboBox;
class QDateEdit;
class QDateTimeEdit;
class QDialog;
class QDoubleSpinBox;
class QLabel;
class QPushButton;
class QSpinBox;
class QTableWidget;
namespace fincept::ui {
class TimeSeriesChart;
}
namespace fincept::screens {

class EnergyResearchDesk : public QWidget {
    Q_OBJECT
  public:
    explicit EnergyResearchDesk(QWidget* parent = nullptr);
    void set_section(const QString& slug);
    void accept(const QString& action, const QJsonObject& data);

  signals:
    void requested(const QString& action, const QJsonObject& args);

  protected:
    void hideEvent(QHideEvent* event) override;

  private:
    void run(const QString& action);
    void display_group();
    void draw_history();
    void configure();
    void inputs_changed();
    void open_fred();
    void show_fred(const QJsonObject& data);
    void close_fred();
    void option_settings();
    QString section_, quote_file_;
    QJsonObject result_, option_parameters_;
    int view_revision_ = 0, fred_revision_ = 0;
    bool configuring_ = false;
    QComboBox *series_, *freq_, *asset_, *group_, *metric_, *op_, *schedule_, *retention_, *transform_, *tail_,
        *horizon_, *direction_;
    QCheckBox *asof_on_, *notify_, *tradable_;
    QDateTimeEdit* asof_;
    QDoubleSpinBox *threshold_, *rule_threshold_, *fees_, *slippage_;
    QSpinBox *cooldown_, *window_, *min_history_;
    QPushButton *refresh_, *primary_, *load_file_, *remove_, *weather_, *save_schedule_, *evaluate_, *detail_,
        *archive_, *agency_, *fred_, *option_settings_, *clear_quotes_;
    QLabel* summary_;
    ui::TimeSeriesChart* chart_;
    QTableWidget* table_;
    QPointer<QDialog> fred_dialog_;
    QString fred_series_, fred_vintage_;
};
} // namespace fincept::screens
