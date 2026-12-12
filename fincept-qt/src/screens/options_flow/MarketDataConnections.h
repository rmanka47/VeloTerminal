#pragma once

#include "services/unusual_whales/MarketDataSnapshot.h"

#include <QWidget>

#include <array>
#include <optional>

class QNetworkAccessManager;
class QComboBox;
class QLineEdit;
class QPushButton;
class QLabel;
class QTableWidget;
class QTimer;
class QSpinBox;

namespace fincept::services {
class QuantDataClient;
}
namespace fincept::screens {

class MarketDataConnections final : public QWidget {
  public:
    explicit MarketDataConnections(QWidget* parent = nullptr, QNetworkAccessManager* network = nullptr);
    void set_source(bool live, bool has_key);
    void open(marketdesk::Feature feature, const QString& ticker);
    void cancel();

  private:
    void clear();
    void request(int index);
    void run_checks();
    void result(const QJsonObject& data);
    void fail(const QString& detail);
    void describe_check(int i, const QString& state, const QString& reason, QDateTime when = {});
    void render();
    void update_stamp();
    void controls();
    void selection_details();
    QString symbol() const;
    services::QuantDataClient* client_;
    QComboBox* feature_;
    QLineEdit* symbol_;
    QLineEdit* expiry_;
    QComboBox* right_;
    QSpinBox* page_;
    QLabel* detail_;
    QTableWidget* checks_;
    QTableWidget* rows_;
    QLabel* stamp_;
    QLabel* help_;
    QPushButton* fetch_;
    QPushButton* check_;
    QPushButton* preview_;
    QTimer* clock_;
    std::array<std::optional<marketdesk::Snapshot>, 3> snapshots_;
    bool live_ = false, has_key_ = false, testing_ = false;
    int pending_ = -1;
    quint64 credential_generation_ = 0;
};

} // namespace fincept::screens
