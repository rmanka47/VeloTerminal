#pragma once

#include "storage/secure/SecureStorage.h"

#include <QNetworkAccessManager>
#include <QNetworkReply>

#include <cstring>

namespace fincept::test::uw {
class MemorySecrets final : public ISecretBackend {
    QHash<QString, QString> values_;

  public:
    SecretRead read(const QString& key) override {
        return values_.contains(key) ? SecretRead::found_value(values_.value(key)) : SecretRead::not_found();
    }
    Result<void> write(const QString& key, const QString& value) override {
        values_.insert(key, value);
        return Result<void>::ok();
    }
    Result<void> erase(const QString& key) override {
        values_.remove(key);
        return Result<void>::ok();
    }
    Result<void> erase_all() override {
        values_.clear();
        return Result<void>::ok();
    }
};

class LocalReply final : public QNetworkReply {
    QByteArray data_;
    qsizetype pos_ = 0;

  public:
    LocalReply(const QNetworkRequest& request, QObject* parent) : QNetworkReply(parent) {
        setRequest(request);
        setUrl(request.url());
        open(QIODevice::ReadOnly | QIODevice::Unbuffered);
    }
    void set_retry_after(const QByteArray& value) { setRawHeader("Retry-After", value); }
    void set_declared_size(qint64 size) { setHeader(QNetworkRequest::ContentLengthHeader, size); }
    void complete(int status, const QByteArray& data, bool final = true) {
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute, status);
        if (status == 302)
            setAttribute(QNetworkRequest::RedirectionTargetAttribute, QUrl("https://other.invalid"));
        data_.append(data);
        emit readyRead();
        if (!final)
            return;
        setFinished(true);
        emit finished();
    }
    void abort() override {
        setError(OperationCanceledError, "Cancelled");
        setFinished(true);
        emit finished();
    }
    qint64 bytesAvailable() const override { return data_.size() - pos_ + QNetworkReply::bytesAvailable(); }

  protected:
    qint64 readData(char* data, qint64 size) override {
        const auto n = qMin<qint64>(size, data_.size() - pos_);
        if (n > 0)
            std::memcpy(data, data_.constData() + pos_, size_t(n));
        pos_ += n;
        return n;
    }
};

class RecordingNetwork final : public QNetworkAccessManager {
  public:
    int calls = 0;
    Operation operation = UnknownOperation;
    QNetworkRequest request;
    QByteArray body;
    LocalReply* reply = nullptr;

  protected:
    QNetworkReply* createRequest(Operation op, const QNetworkRequest& req, QIODevice* data) override {
        ++calls;
        operation = op;
        request = req;
        body = data ? data->readAll() : QByteArray{};
        reply = new LocalReply(req, this);
        return reply;
    }
};

} // namespace fincept::test::uw
