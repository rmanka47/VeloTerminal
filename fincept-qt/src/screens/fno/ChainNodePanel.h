#pragma once

#include "services/markets/MarketDataTypes.h"
#include "services/quant_data/QuantDataAnalytics.h"

#include <QMap>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;

namespace fincept::services {
class QuantDataClient;
namespace options {
struct OptionChain;
}
}

namespace fincept::screens::fno {

class OptionChainTable;
class StrikePriceChart;

// A separate, opt-in display around the chain. It never supplies a quote or a token to the trading system.
class ChainNodePanel final : public QWidget {
  public:
    explicit ChainNodePanel(OptionChainTable* table, bool sample, QWidget* parent);
    void set_chain_context(const services::options::OptionChain& chain, bool retrieval_date = false);
    void clear_context();
    static void show_example(QWidget* parent);

  protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

  private:
    void bind_history();
    void stop_history();
    void fetch_levels();
    void refresh();
    void set_sample(const QString& ticker);

    OptionChainTable* table_;
    bool sample_;
    quantdata::AnalyticsQuery query_;
    QString source_;
    bool retrieval_date_ = false;
    QString future_;
    QStringList topics_;
    QVector<services::HistoryPoint> cash_bars_, future_bars_;
    quantdata::AnalyticsPage exposure_;
    QString price_error_, exposure_message_;
    services::QuantDataClient* client_ = nullptr;
    QPushButton* expand_ = nullptr;
    QWidget* body_ = nullptr;
    QComboBox* market_ = nullptr;
    QCheckBox* levels_ = nullptr;
    QPushButton* fetch_ = nullptr;
    QLabel* info_ = nullptr;
    QLabel* exposure_info_ = nullptr;
    StrikePriceChart* chart_ = nullptr;
};

} // namespace fincept::screens::fno
