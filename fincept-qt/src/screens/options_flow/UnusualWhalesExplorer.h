#pragma once

#include "services/unusual_whales/UnusualWhalesExplorerData.h"

#include <QDateTime>
#include <QWidget>

class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QScrollArea;
class QTableWidget;
namespace fincept::services {
class QuantDataClient;
class FullTapeDownload;
} // namespace fincept::services

namespace fincept::screens {
class UnusualWhalesExplorer : public QWidget {
  public:
    explicit UnusualWhalesExplorer(QWidget* parent = nullptr);
    void set_source(bool live, bool has_key);
    void cancel();
    void select_operation(const QString& path);

  protected:
    void hideEvent(QHideEvent* event) override;
    void showEvent(QShowEvent* event) override;

  private:
    void filter_datasets();
    void select_dataset();
    void make_inputs();
    void input_changed();
    void load();
    void show_offline();
    void clear_results();
    void show_rows(const QJsonArray& rows);
    void render_page();
    void select_row();
    void next_provider_page();
    void save_tape();
    void ask_about_row();
    QString selected_draft() const;
    unusualwhales::Inputs read_inputs() const;
    services::QuantDataClient* client_;
    services::FullTapeDownload* tape_;
    QLineEdit* search_;
    QComboBox* category_;
    QComboBox* picker_;
    QLabel* description_;
    QLabel* status_;
    QScrollArea* inputs_;
    QTableWidget* table_;
    QPlainTextEdit* detail_;
    QPushButton* load_;
    QPushButton* previous_rows_;
    QPushButton* next_rows_;
    QPushButton* next_request_;
    QPushButton* full_response_;
    QPushButton* cancel_tape_;
    QPushButton* ask_row_;
    QMap<QString, QWidget*> fields_;
    const unusualwhales::Dataset* dataset_ = nullptr;
    unusualwhales::Inputs next_inputs_;
    QJsonArray rows_;
    QJsonObject response_;
    QStringList columns_;
    int local_page_ = 0;
    QDateTime retrieved_;
    quint64 credential_generation_ = 0;
    unusualwhales::Inputs applied_;
    bool downloading_ = false, schema_ = true;
    bool live_ = false, has_key_ = false, loading_ = false;
};
} // namespace fincept::screens
