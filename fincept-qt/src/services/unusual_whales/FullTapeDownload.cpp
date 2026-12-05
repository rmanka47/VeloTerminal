#include "services/unusual_whales/FullTapeDownload.h"

#include "services/quant_data/QuantDataClient.h"
#include "services/unusual_whales/UnusualWhalesRequest.h"
#include "storage/secure/SecureStorage.h"

#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QTimeZone>
#include <QtEndian>

namespace fincept::services {
namespace {
constexpr qsizetype chunk_size = 64 * 1024;
constexpr qsizetype eocd_length = 22;
constexpr qsizetype zip_tail_size = eocd_length + 65535;

bool has_zip_ending(const QByteArray& tail, qint64 length) {
    // EOCD is followed only by its declared comment. ZIP64 also carries this
    // record, using sentinel values where the classic counters overflow.
    const QByteArray magic("PK\x05\x06", 4);
    qsizetype from = tail.size() - eocd_length;
    while (from >= 0) {
        const auto pos = tail.lastIndexOf(magic, from);
        if (pos < 0)
            break;
        const char* record = tail.constData() + pos;
        const auto comment = qFromLittleEndian<quint16>(record + 20);
        if (pos + eocd_length + comment == tail.size()) {
            const auto directory_size = qFromLittleEndian<quint32>(record + 12);
            const auto directory_offset = qFromLittleEndian<quint32>(record + 16);
            const qint64 record_pos = length - tail.size() + pos;
            if (directory_offset == 0xffffffff || directory_size == 0xffffffff ||
                qint64(directory_offset) + directory_size <= record_pos)
                return true;
        }
        from = pos - 1;
    }
    return false;
}

QString status_error(int status) {
    if (status >= 300 && status < 400)
        return FullTapeDownload::tr("Unusual Whales redirected the download. The API token was not forwarded.");
    if (status == 401)
        return FullTapeDownload::tr("Unusual Whales rejected the saved API token.");
    if (status == 402 || status == 403)
        return FullTapeDownload::tr("Unusual Whales denied access to this tape. Check the plan’s historical lookback. "
                                    "Trials allow up to 30 calendar days.");
    if (status == 404)
        return FullTapeDownload::tr("No full tape is available for this date.");
    if (status == 429)
        return FullTapeDownload::tr("The Unusual Whales rate limit was reached. Try again later.");
    return FullTapeDownload::tr("Unusual Whales returned HTTP %1 for the tape download.").arg(status);
}
} // namespace

FullTapeDownload::FullTapeDownload(QObject* parent) : QObject(parent), network_(new QNetworkAccessManager(this)) {
    init_watch();
}

FullTapeDownload::FullTapeDownload(QNetworkAccessManager& network, QObject* parent)
    : QObject(parent), network_(&network) {
    init_watch();
}

void FullTapeDownload::init_watch() {
    watch_.setInterval(1000);
    connect(&watch_, &QTimer::timeout, this, [this] { check_key(); });
}

FullTapeDownload::~FullTapeDownload() {
    cancel();
}

void FullTapeDownload::cancel() {
    watch_.stop();
    if (auto* reply = reply_.data()) {
        reply_.clear();
        disconnect(reply, nullptr, this, nullptr);
        reply->abort();
        reply->deleteLater();
    }
    if (out_) {
        out_->cancelWriting();
        out_.reset();
    }
    head_.clear();
    tail_.clear();
    written_ = 0;
    destination_.clear();
}

void FullTapeDownload::reject(const QString& reason) {
    cancel();
    emit failed(reason);
}

void FullTapeDownload::start(const QDate& session, const QString& destination) {
    cancel();
    const QDate today = QDateTime::currentDateTimeUtc().toTimeZone(QTimeZone("America/New_York")).date();
    if (!session.isValid() || session < QDate(2022, 1, 1) || session > today) {
        emit failed(tr("Choose a trading date from January 1, 2022 through today in New York."));
        return;
    }
    if (!QFileInfo(destination).isAbsolute() || QFileInfo(destination).fileName().isEmpty()) {
        emit failed(tr("Choose a local ZIP file destination."));
        return;
    }
    auto& store = SecureStorage::instance();
    const auto key = store.read(QuantDataClient::credential_name());
    if (!key.found() || !unusualwhales::valid_token(key.value)) {
        emit failed(tr("Save a valid Unusual Whales API key before downloading the tape."));
        return;
    }
    out_ = std::make_unique<QSaveFile>(destination);
    out_->setDirectWriteFallback(false);
    if (!out_->open(QIODevice::WriteOnly)) {
        reject(tr("Could not open a temporary file in the selected folder."));
        return;
    }
    generation_ = store.generation();
    destination_ = destination;
    const QUrl url(QStringLiteral("https://api.unusualwhales.com/api/option-trades/full-tape/") +
                   session.toString(Qt::ISODate));
    auto request = unusualwhales::authenticated_request(url, key.value, "application/zip", 60000);
    request.setRawHeader("Accept-Encoding", "identity");
    reply_ = network_->get(request);
    reply_->setReadBufferSize(chunk_size * 4);
    connect(reply_, &QNetworkReply::readyRead, this, &FullTapeDownload::drain);
    connect(reply_, &QNetworkReply::finished, this, &FullTapeDownload::finish);
    connect(reply_, &QNetworkReply::downloadProgress, this, &FullTapeDownload::progress);
    watch_.start();
}

bool FullTapeDownload::check_key() {
    if (!reply_)
        return false;
    auto& store = SecureStorage::instance();
    const auto now = store.generation();
    if (now != generation_) {
        const auto key = store.read(QuantDataClient::credential_name());
        if (!key.found() || reply_->request().rawHeader("Authorization") != "Bearer " + key.value.toLatin1()) {
            reject(tr("The saved Unusual Whales key changed. Start the download again."));
            return false;
        }
        generation_ = now;
    }
    return true;
}

void FullTapeDownload::drain() {
    if (!reply_ || !check_key())
        return;
    const int status = reply_->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (!status)
        return;
    if (status != 200) {
        reject(status_error(status));
        return;
    }
    while (reply_->bytesAvailable() > 0) {
        const auto chunk = reply_->read(chunk_size);
        if (chunk.isEmpty()) {
            reject(tr("Could not read the tape download."));
            return;
        }
        if (head_.size() < 4)
            head_ += chunk.first(qMin<qsizetype>(chunk.size(), 4 - head_.size()));
        if (head_.size() == 4 && head_ != QByteArray("PK\x03\x04", 4) && head_ != QByteArray("PK\x05\x06", 4)) {
            reject(tr("Unusual Whales did not return a ZIP archive."));
            return;
        }
        if (out_->write(chunk) != chunk.size()) {
            reject(tr("Could not write the selected ZIP file. Check the folder and available disk space."));
            return;
        }
        written_ += chunk.size();
        tail_ += chunk;
        if (tail_.size() > zip_tail_size)
            tail_.remove(0, tail_.size() - zip_tail_size);
    }
}

void FullTapeDownload::finish() {
    if (!reply_ || !check_key())
        return;
    const int status = reply_->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status && status != 200) {
        reject(status_error(status));
        return;
    }
    if (reply_->error() != QNetworkReply::NoError || status != 200) {
        reject(tr("The Unusual Whales tape download was interrupted."));
        return;
    }
    drain();
    if (!reply_)
        return;
    const auto declared_length = reply_->header(QNetworkRequest::ContentLengthHeader);
    bool known_length = false;
    const auto expected = declared_length.toLongLong(&known_length);
    if ((known_length && expected >= 0 && written_ != expected) || head_.size() != 4 ||
        !has_zip_ending(tail_, written_)) {
        reject(tr("The ZIP download was incomplete."));
        return;
    }
    if (!out_->commit()) {
        reject(tr("Could not save the completed tape ZIP in the selected folder."));
        return;
    }
    out_.reset();
    const QString path = destination_;
    cancel();
    emit saved(path);
}
} // namespace fincept::services
