#pragma once

#include <QDateTime>
#include <QJsonValue>
#include <QList>
#include <QPair>
#include <QWidget>

class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QTreeWidget;
class QTimer;
class QWebSocket;

namespace fincept::screens {
class UnusualWhalesStream final : public QWidget {
    Q_OBJECT
  public:
    explicit UnusualWhalesStream(QWidget* parent = nullptr);
    void set_source(bool live, bool has_key);
    void stop();

  signals:
    void latest_event(QDateTime observed, QDateTime received);
    void session_ended();

  protected:
    void hideEvent(QHideEvent* event) override;

  private:
    void start();
    void reset();
    void update_controls();
    void append_event(const QJsonValue& payload);
    void flush_events();
    void finish(const QString& message);
    void example();
    QComboBox* channel_;
    QLineEdit* symbol_;
    QPushButton* start_;
    QPushButton* stop_;
    QLabel* status_;
    QLabel* count_;
    QTreeWidget* feed_;
    QPlainTextEdit* detail_;
    QTimer* flush_;
    QTimer* deadline_;
    QWebSocket* socket_ = nullptr;
    bool live_ = false;
    bool has_key_ = false;
    quint64 key_generation_ = 0;
    quint64 received_ = 0;
    quint64 clipped_ = 0;
    QString active_channel_;
    QString last_ticker_ = QStringLiteral("SPY");
    QString last_contract_;
    bool showing_futures_ = false;
    QDateTime observed_time_, received_time_;
    QList<QPair<QString, QByteArray>> pending_;
};
} // namespace fincept::screens
