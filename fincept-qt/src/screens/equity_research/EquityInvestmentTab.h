#pragma once

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QTableWidget;
class QTabWidget;
class QTimer;

namespace fincept::screens {
class EquityInvestmentTab : public QWidget {
    Q_OBJECT
  public:
    explicit EquityInvestmentTab(QWidget* parent = nullptr);
    void set_symbol(const QString& symbol);
    void apply_reference(double price, const QString& observed, const QString& source);

  signals:
    void research_requested(const QString& symbol);
    void quote_requested(const QString& symbol);

  private:
    void request(const QString& action, QJsonObject extra = {});
    void display(const QJsonObject& result);
    void display_valuations(const QJsonArray& values);
    void new_event(const QJsonObject& row = {});
    void create_watchlist();
    QJsonObject plan() const;
    void remember();
    void changed(bool calculate);
    void refresh_reference_label();
    QString symbol_, filing_, profile_, export_path_;
    QJsonObject report_, specs_;
    QJsonArray stages_;
    QHash<QString, QJsonObject> drafts_;
    QHash<QString, int> draft_versions_;
    int version_ = 0;
    quint64 generation_ = 0, edit_revision_ = 0, read_request_ = 0;
    bool filling_ = false, dirty_ = false, writing_ = false, calculating_ = false;
    QTabWidget* pages_;
    QComboBox *starter_, *filings_;
    QLabel *status_, *source_, *method_, *fact_detail_, *event_caption_;
    QPushButton *save_, *export_, *open_filing_;
    QTableWidget *facts_, *assumptions_, *values_, *events_, *notes_, *history_;
    QLineEdit *reference_, *ref_time_;
    QCheckBox* hypothetical_;
    QString ref_source_;
    QHash<QString, QLineEdit*> overrides_;
    QPlainTextEdit *thesis_, *invalidates_, *next_;
    QTimer* debounce_;
};
} // namespace fincept::screens
