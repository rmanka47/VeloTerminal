#pragma once

#include <QJsonObject>
#include <QObject>
#include <QThread>
#include <QUrl>

namespace fincept::services {

// One anonymous HTTP client for the dashboard's Fincept check. The owner and
// result signal live on the application thread. Only the HTTP work moves.
class HealthProbe final : public QObject {
    Q_OBJECT
  public:
    static constexpr int timeout_ms = 5000;
    // Qt's default idle window can run out before the next 120 s poll.
    static constexpr int keep_connection_seconds = 180;

    explicit HealthProbe(QObject* parent = nullptr);
    ~HealthProbe() override;

    /// Called on the owner thread. Concurrent requests share the pending result.
    void request(const QUrl& base);

  signals:
    void completed(const QJsonObject& reading, const QByteArray& poll_interval, const QByteArray& retry_after);

  private:
    struct Transport;
    void stop();

    QThread io_;
    Transport* transport_ = nullptr;
    bool pending_ = false;
    bool stopped_ = false;
};

} // namespace fincept::services
