#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QWidget>

class QComboBox;
class QDateEdit;
class QLabel;
class QPushButton;
class QStackedWidget;
class QTableWidget;
class QCheckBox;

namespace fincept::ui {
class CandleChart;
}
namespace fincept::screens {
class EnergyMarkets final : public QWidget {
    Q_OBJECT
  public:
    explicit EnergyMarkets(QWidget* parent = nullptr);
    void set_section(const QString& slug);
    void accept(const QString& action, const QJsonObject& result);
  signals:
    void requested(const QString& action, const QJsonObject& args);

  private:
    void request(const QString& action, const QJsonObject& args = {});
    void reload_history();
    void change_symbol();
    void import_prices();
    void add_symbol();
    void render_universe(const QJsonArray& watchlist, const QJsonArray& operations);
    void render_options(const QJsonObject& data);
    void option_controls();
    void reset_options();
    QWidget* controls_;
    QStackedWidget* pages_;
    QComboBox *symbol_, *operation_;
    QLabel *status_, *info_, *history_status_, *option_note_, *option_status_;
    QPushButton *remove_, *equity_, *import_, *prices_fetch_, *fetch_, *preview_;
    QTableWidget *list_, *option_table_;
    QDateEdit *session_, *expiry_;
    QCheckBox* with_expiry_;
    ui::CandleChart* candle_;
    QString pending_, section_, history_symbol_;
    bool loaded_ = false;
};
} // namespace fincept::screens
