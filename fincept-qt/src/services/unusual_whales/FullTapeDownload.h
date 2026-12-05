#pragma once

#include <QDate>
#include <QObject>
#include <QPointer>
#include <QSaveFile>
#include <QTimer>

#include <memory>

class QNetworkAccessManager;
class QNetworkReply;

namespace fincept::services {

/// A single user-initiated historical ZIP transfer. The destination is replaced only at successful commit.
class FullTapeDownload final : public QObject {
    Q_OBJECT
  public:
    explicit FullTapeDownload(QObject* parent = nullptr);
    explicit FullTapeDownload(QNetworkAccessManager& network, QObject* parent = nullptr);
    ~FullTapeDownload() override;

    void start(const QDate& session, const QString& destination);
    void cancel();

  signals:
    void progress(qint64 received, qint64 total);
    void saved(const QString& destination);
    void failed(const QString& reason);

  private:
    void init_watch();
    bool check_key();
    void drain();
    void finish();
    void reject(const QString& reason);

    QNetworkAccessManager* network_;
    QPointer<QNetworkReply> reply_;
    QTimer watch_;
    std::unique_ptr<QSaveFile> out_;
    QString destination_;
    QByteArray head_, tail_;
    quint64 generation_ = 0;
    qint64 written_ = 0;
};
} // namespace fincept::services
