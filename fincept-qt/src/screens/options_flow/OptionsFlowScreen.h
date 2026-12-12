#pragma once

#include "screens/common/ISectionLinked.h"
#include "services/quant_data/QuantDataAnalytics.h"
#include "services/quant_data/QuantDataFlow.h"

#include <QSet>
#include <QWidget>

#include <array>

class QCheckBox;
class QComboBox;
class QDateEdit;
class QDoubleSpinBox;
class QGridLayout;
class QHideEvent;
class QLabel;
class QLineEdit;
class QPushButton;
class QResizeEvent;
class QStackedWidget;
class QTabBar;
class QTableWidget;
class QTimer;

namespace fincept::services {
class QuantDataClient;
}

namespace fincept::screens {

class MarketDataConnections;
class OptionsFlowChart;
class UnusualWhalesAccountPanel;
class UnusualWhalesExplorer;
class UnusualWhalesIndicatorChart;
class UnusualWhalesStream;

class OptionsFlowScreen : public QWidget, public ISectionLinked {
    Q_OBJECT

  public:
    explicit OptionsFlowScreen(QWidget* parent = nullptr);
    void open_indicator_chart(const QString& ticker = {});
    bool open_section(const QString& section, const QString& focus = {}) override;

  protected:
    void resizeEvent(QResizeEvent* event) override;
    void hideEvent(QHideEvent* event) override;

  private:
    void build_ui();
    void arrange_filters(bool narrow);
    void switch_view();
    void accept_analytics(const quantdata::AnalyticsPage& page);
    bool chart_view() const;
    quantdata::AnalyticsKind chart_kind() const;
    quantdata::AnalyticsQuery chart_query() const;
    void reset_view();
    void request_page(bool append);
    void accept_page(const quantdata::FlowPage& page);
    void show_failure(const QString& message);
    void show_selection();
    void update_controls();
    void manage_key();
    void update_provenance();
    QLabel* provenance_ = nullptr;
    QDateTime observed_, received_;
    bool stream_clock_ = false;
    bool source_failed_ = false;
    MarketDataConnections* connections_ = nullptr;
    bool live() const;
    quantdata::FlowQuery query() const;

    services::QuantDataClient* client_ = nullptr;
    QComboBox* source_ = nullptr;
    QPushButton* key_ = nullptr;
    QPushButton* refresh_ = nullptr;
    QCheckBox* automatic_ = nullptr;
    QTimer* timer_ = nullptr;
    QDateEdit* session_ = nullptr;
    QLineEdit* ticker_ = nullptr;
    QDoubleSpinBox* premium_ = nullptr;
    QCheckBox* week_ = nullptr;
    QCheckBox* sweeps_ = nullptr;
    QGridLayout* filters_ = nullptr;
    std::array<QWidget*, 6> fields_{};
    QTabBar* views_ = nullptr;
    QStackedWidget* contents_ = nullptr;
    OptionsFlowChart* chart_ = nullptr;
    UnusualWhalesAccountPanel* account_ = nullptr;
    UnusualWhalesIndicatorChart* indicators_ = nullptr;
    UnusualWhalesExplorer* explorer_ = nullptr;
    UnusualWhalesStream* stream_ = nullptr;
    QCheckBox* exact_expiry_ = nullptr;
    QDateEdit* expiration_ = nullptr;
    QTableWidget* table_ = nullptr;
    QLabel* status_ = nullptr;
    QLabel* timestamps_ = nullptr;
    QLabel* details_ = nullptr;
    QPushButton* more_ = nullptr;

    QVector<quantdata::FlowTrade> trades_;
    QSet<QString> displayed_ids_;
    QSet<QByteArray> used_cursors_;
    QJsonArray cursor_;
    QDateTime latest_trade_;
    bool loading_ = false;
    bool append_ = false;
    bool has_key_ = false;
    bool narrow_ = false;
};

} // namespace fincept::screens
