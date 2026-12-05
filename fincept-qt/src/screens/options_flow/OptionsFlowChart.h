#pragma once

#include "services/quant_data/QuantDataAnalytics.h"

#include <QWidget>

class QLabel;
class QStackedWidget;

namespace fincept::ui {
class TimeSeriesChart;
}

namespace fincept::screens {

class GammaStrikePlot;

class OptionsFlowChart : public QWidget {
  public:
    explicit OptionsFlowChart(QWidget* parent = nullptr);
    void show_message(const QString& message);
    void show_page(quantdata::AnalyticsKind kind, const quantdata::AnalyticsPage& page);

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    void show_gamma();
    void show_drift();
    void select_point(int index);

    quantdata::AnalyticsKind kind_ = quantdata::AnalyticsKind::Gamma;
    quantdata::AnalyticsPage page_;
    int selected_ = -1;
    QLabel* heading_;
    QLabel* axes_;
    QLabel* message_;
    QLabel* readout_;
    QStackedWidget* stack_;
    GammaStrikePlot* gamma_;
    ui::TimeSeriesChart* drift_;
};

} // namespace fincept::screens
