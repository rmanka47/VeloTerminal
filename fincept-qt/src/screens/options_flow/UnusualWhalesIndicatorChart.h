#pragma once

#include "services/unusual_whales/ChartIndicatorData.h"
#include "services/unusual_whales/ChartOptionsStudies.h"

#include <QWidget>

class QComboBox;
class QDateEdit;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
namespace fincept::services {
class QuantDataClient;
}
namespace fincept::ui {
class TimeSeriesChart;
}

namespace fincept::screens {

class UnusualWhalesIndicatorChart : public QWidget {
    Q_OBJECT
  public:
    explicit UnusualWhalesIndicatorChart(QWidget* parent = nullptr);
    void set_source(bool live, bool has_key);
    void set_ticker(const QString& ticker);
    void cancel();

  protected:
    void showEvent(QShowEvent* event) override;

  private:
    struct Layer {
        QString id;
        bool options = false;
        int period = 14;
        QString series = QStringLiteral("close");
        bool visible = true;
        uwstudies::Result data;
    };

    uwindicators::Query technical_query(const Layer& layer) const;
    uwstudies::Query options_query(const Layer& layer) const;
    QString layer_name(const Layer& layer) const;
    QString issue(const Layer& layer) const;
    void choose_indicator();
    void change_context();
    void render();
    void load();
    QUrl endpoint_for(int index) const;
    void request_next();
    void receive(const QJsonObject& payload, const QString& failure);
    void load_sample(Layer& layer);

    QLineEdit* ticker_;
    QComboBox* interval_;
    QDateEdit* session_;
    QPushButton* load_;
    QPushButton* remove_;
    QListWidget* layers_list_;
    QLabel* status_;
    ui::TimeSeriesChart* plot_;
    services::QuantDataClient* client_;
    QVector<Layer> layers_;
    uwindicators::Result price_;
    QVector<int> requests_; // -1 represents the underlying price request
    quint64 credential_generation_ = 0;
    bool live_ = false;
    bool has_key_ = false;
    bool loading_ = false;
};

} // namespace fincept::screens
