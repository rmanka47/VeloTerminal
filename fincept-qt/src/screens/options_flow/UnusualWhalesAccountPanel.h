#pragma once

#include "services/unusual_whales/UnusualWhalesAccountActions.h"

#include <QPointer>
#include <QWidget>

class QComboBox;
class QDialog;
class QFormLayout;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QTimer;

namespace fincept::services {
class QuantDataClient;
}
namespace fincept::screens {
class UnusualWhalesAccountPanel final : public QWidget {
    Q_OBJECT
  public:
    explicit UnusualWhalesAccountPanel(QWidget* parent = nullptr);
    void set_source(bool live);
    void cancel();

  signals:
    void inspect_dataset(const QString& path);

  protected:
    void hideEvent(QHideEvent* event) override;
    void showEvent(QShowEvent* event) override;

  private:
    uwaccount::Action action() const;
    void select_action();
    void sync_mode();
    QString example_filter() const;
    void review();
    bool sync_credentials();
    void finish(const QString& message);
    Result<uwaccount::Request> draft() const;

    bool live_ = false;
    bool sending_ = false;
    quint64 context_generation_ = 0;
    QPointer<QDialog> confirmation_;
    bool credential_bound_ = false;
    quint64 stored_generation_ = 0;
    QByteArray private_stamp_;
    QTimer* credential_watch_;
    services::QuantDataClient* client_;
    QWidget* inputs_;
    QFormLayout* form_;
    QComboBox *action_, *color_, *alert_type_, *alert_status_, *mode_;
    QLineEdit *id_, *name_;
    QPlainTextEdit *symbols_, *filter_, *output_;
    QLabel *note_, *status_;
    QPushButton *inspect_, *filters_, *grammar_, *example_, *review_;
};
} // namespace fincept::screens
