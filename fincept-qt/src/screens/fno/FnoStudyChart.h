#pragma once

#include "services/markets/MarketDataTypes.h"

#include <QMap>
#include <QPointer>
#include <QWidget>

class QDialog;

namespace fincept::screens::fno {

/// Studies use the selected instrument's already loaded intraday bars.
class FnoStudyChart final : public QWidget {
  public:
    explicit FnoStudyChart(bool sample, QWidget* parent);
    void set_series(const QVector<services::HistoryPoint>& bars, const QMap<qint64, double>& levels, double basis,
                    bool projected);
    void edit_indicators();

  protected:
    void paintEvent(QPaintEvent*) override;

  private:
    enum class Pane { Price, Percent, Macd };
    struct Study {
        QString kind;
        int period;
        int color_slot;
        QString label() const;
    };
    struct Line {
        QString label;
        QVector<double> values;
        int color_slot;
        Pane pane;
        Qt::PenStyle style;
        bool histogram;
    };
    void rebuild();
    bool has_pane(Pane pane) const;

    QVector<services::HistoryPoint> bars_;
    QMap<qint64, double> levels_;
    double basis_ = 0;
    bool projected_ = false;
    bool sample_;
    QVector<Study> studies_;
    QVector<Line> lines_;
    QPointer<QDialog> dialog_;
    int next_color_ = 0;
};

} // namespace fincept::screens::fno
