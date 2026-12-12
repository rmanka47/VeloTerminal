#pragma once
#include <QJsonObject>
#include <QVector>
#include <QWidget>

class QComboBox;
class QPushButton;
class QTableWidget;
class QLabel;

namespace fincept::screens {
class DecisionChart;

// One view model per decision time. Both arms keep the same observation clock.
class ReplayReview final : public QWidget {
  public:
    explicit ReplayReview(QWidget* parent = nullptr);
    void load(const QJsonObject& result);
    void select_decision(const QString& split, const QString& timestamp);
    QTableWidget* summary() const { return summary_; }

  private:
    void select_split();
    void show_decision();
    struct Pair {
        QJsonObject baseline;
        QJsonObject filtered;
    };
    QVector<Pair> decisions_;
    QJsonObject run_;
    QTableWidget* summary_;
    QComboBox *split_, *time_;
    QPushButton *prev_, *next_;
    DecisionChart* chart_;
    QLabel *source_, *observation_, *result_;
};
} // namespace fincept::screens
