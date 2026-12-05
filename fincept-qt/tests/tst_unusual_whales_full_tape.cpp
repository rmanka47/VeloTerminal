#include "UnusualWhalesTestTransport.h"
#include "services/quant_data/QuantDataClient.h"
#include "services/unusual_whales/FullTapeDownload.h"

#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

using namespace fincept;
using namespace fincept::test::uw;
using services::FullTapeDownload;

std::unique_ptr<ISecretBackend> fincept::make_default_secret_backend() {
    return std::make_unique<MemorySecrets>();
}

namespace {
const QDate market_date(2025, 7, 25);
QByteArray zip() {
    // ZIP_STORED archive containing tape.csv with a single, fictional SPY row.
    return QByteArray::fromHex(
        "504b03041400000000000000f95a896f1cdf120000001200000008000000746170652e6373767469636b65722c73697a650a"
        "5350592c320a504b010214031400000000000000f95a896f1cdf120000001200000008000000000000000000000080010000"
        "0000746170652e637376504b0506000000000100010036000000380000000000");
}
QByteArray contents(const QString& file) {
    QFile f(file);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray{};
}
bool put(const QString& file, const QByteArray& data) {
    QFile f(file);
    return f.open(QIODevice::WriteOnly) && f.write(data) == data.size();
}
} // namespace

class TestFullTape : public QObject {
    Q_OBJECT
  private slots:
    void init() { SecureStorage::instance().set_backend_for_testing(std::make_unique<MemorySecrets>()); }
    void explicit_date_path_and_key_required() {
        RecordingNetwork net;
        FullTapeDownload transfer(net);
        QSignalSpy failures(&transfer, &FullTapeDownload::failed);
        QTemporaryDir dir;
        const auto dest = dir.filePath("tape.zip");
        auto& secrets = SecureStorage::instance();
        QVERIFY(secrets.store_verified("quant_data/api_key", "other-provider-token").is_ok());
        transfer.start(market_date, dest);
        QVERIFY(secrets.store_verified(services::QuantDataClient::credential_name(), "uw-fixture").is_ok());
        transfer.start(QDate(2019, 1, 1), dest);
        transfer.start(QDate::currentDate().addYears(2), dest);
        transfer.start(market_date, QStringLiteral("relative.zip"));
        QCOMPARE(failures.size(), 4);
        QCOMPARE(net.calls, 0);
        QVERIFY(QDir(dir.path()).entryList(QDir::Files | QDir::Hidden).isEmpty());
    }

    void complete_zip_commits_atomically() {
        RecordingNetwork net;
        FullTapeDownload transfer(net);
        QSignalSpy failures(&transfer, &FullTapeDownload::failed), success(&transfer, &FullTapeDownload::saved);
        QTemporaryDir dir;
        const auto dest = dir.filePath("saved.zip");
        QVERIFY(put(dest, "previous version"));
        QVERIFY(SecureStorage::instance()
                    .store_verified(services::QuantDataClient::credential_name(), "uw-fixture")
                    .is_ok());
        transfer.start(market_date, dest);
        QCOMPARE(net.operation, QNetworkAccessManager::GetOperation);
        QCOMPARE(net.request.url(), QUrl("https://api.unusualwhales.com/api/option-trades/full-tape/2025-07-25"));
        QCOMPARE(net.request.rawHeader("Authorization"), QByteArray("Bearer uw-fixture"));
        QCOMPARE(net.request.rawHeader("Accept"), QByteArray("application/zip"));
        QCOMPARE(net.request.attribute(QNetworkRequest::RedirectPolicyAttribute).toInt(),
                 int(QNetworkRequest::ManualRedirectPolicy));
        QVERIFY(net.reply->readBufferSize() > 0 && net.reply->readBufferSize() <= 512 * 1024);
        const auto bytes = zip();
        net.reply->set_declared_size(bytes.size());
        net.reply->complete(200, bytes.first(2), false);
        net.reply->complete(200, bytes.mid(2, 20), false);
        QCOMPARE(contents(dest), QByteArray("previous version"));
        QVERIFY(SecureStorage::instance().store_verified("unrelated/key", "value").is_ok());
        net.reply->complete(200, bytes.mid(22));
        QCOMPARE(failures.size(), 0);
        QCOMPARE(success.size(), 1);
        QCOMPARE(success.first().first().toString(), dest);
        QCOMPARE(contents(dest), bytes);
        QCOMPARE(QDir(dir.path()).entryList(QDir::Files | QDir::Hidden), QStringList{"saved.zip"});
    }

    void cancel_corruption_redirect_and_rotation_discard_temporary_file() {
        RecordingNetwork net;
        FullTapeDownload transfer(net);
        QSignalSpy failures(&transfer, &FullTapeDownload::failed), success(&transfer, &FullTapeDownload::saved);
        QTemporaryDir dir;
        const auto dest = dir.filePath("tape.zip");
        QVERIFY(put(dest, "original"));
        auto& store = SecureStorage::instance();
        QVERIFY(store.store_verified(services::QuantDataClient::credential_name(), "token-A").is_ok());
        transfer.start(market_date, dest);
        net.reply->complete(200, zip().first(15), false);
        transfer.cancel();
        QCOMPARE(failures.size(), 0);
        transfer.start(market_date, dest);
        net.reply->complete(200, zip().chopped(2));
        transfer.start(market_date, dest);
        net.reply->complete(200, "{\"message\":\"token-A\"}");
        transfer.start(market_date, dest);
        net.reply->complete(302, "token-A");
        transfer.start(market_date, dest);
        net.reply->complete(403, "token-A");
        transfer.start(market_date, dest);
        net.reply->set_declared_size(zip().size() + 100);
        net.reply->complete(200, zip());
        transfer.start(market_date, dest);
        net.reply->complete(200, zip().first(30), false);
        QVERIFY(store.store_verified(services::QuantDataClient::credential_name(), "token-B").is_ok());
        net.reply->complete(200, zip().mid(30));
        QCOMPARE(net.calls, 7);
        QCOMPARE(failures.size(), 6);
        QCOMPARE(success.size(), 0);
        for (const auto& failure : failures)
            QVERIFY(!failure.first().toString().contains("token-A"));
        QCOMPARE(contents(dest), QByteArray("original"));
        QCOMPARE(QDir(dir.path()).entryList(QDir::Files | QDir::Hidden), QStringList{"tape.zip"});
    }
};
QTEST_GUILESS_MAIN(TestFullTape)
#include "tst_unusual_whales_full_tape.moc"
