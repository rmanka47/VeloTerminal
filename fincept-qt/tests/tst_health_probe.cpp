#include "screens/dashboard/ApiHealthText.h"
#include "services/connectivity/HealthProbe.h"

#include <QNetworkProxy>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>
#include <QTimer>

#include <functional>

using fincept::screens::ApiHealthText;
using fincept::services::HealthProbe;

namespace {

// Loopback only. Count actual TCP connections independently of Qt's HTTP
// diagnostics, and record the bytes that made it onto the wire.
struct LocalService {
    QTcpServer server;
    QList<QByteArray> requests;
    int sockets = 0;
    std::function<void(QTcpSocket*)> serve;

    LocalService() {
        QObject::connect(&server, &QTcpServer::newConnection, &server, [this] {
            while (auto* socket = server.nextPendingConnection()) {
                ++sockets;
                QObject::connect(socket, &QTcpSocket::readyRead, socket,
                                 [this, socket, buffer = QByteArray()]() mutable {
                                     buffer += socket->readAll();
                                     if (!buffer.contains("\r\n\r\n"))
                                         return;
                                     requests.append(buffer);
                                     buffer.clear();
                                     serve(socket);
                                 });
            }
        });
    }

    QUrl base() const { return QUrl(QStringLiteral("http://127.0.0.1:%1/api").arg(server.serverPort())); }

    static void success(QTcpSocket* socket) {
        socket->write("HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: keep-alive\r\n"
                      "Set-Cookie: session=private; Path=/\r\nX-Poll-Interval: 120\r\n\r\n{}");
    }
};

} // namespace

class HealthProbeTest final : public QObject {
    Q_OBJECT
  private slots:
    void initTestCase() { QNetworkProxy::setApplicationProxy(QNetworkProxy::NoProxy); }

    void reusesSocketButRequestsFreshAnonymousData() {
        LocalService service;
        QVERIFY(service.server.listen(QHostAddress::LocalHost));
        service.serve = [](QTcpSocket* socket) {
            QTimer::singleShot(60, Qt::PreciseTimer, socket, [socket] { LocalService::success(socket); });
        };

        HealthProbe probe;
        QSignalSpy results(&probe, &HealthProbe::completed);
        auto url = service.base();
        url.setUserName("private");
        url.setPassword("private");
        url.setQuery("key=private");
        url.setFragment("private");
        probe.request(url);
        probe.request(url);
        QTRY_COMPARE(results.count(), 1);
        QCOMPARE(service.requests.size(), 1);
        QCOMPARE(results.first().at(1).toByteArray(), QByteArray("120"));
        const auto first = results.first().first().toJsonObject();
        QVERIFY(first.value("ok").toBool());
        QCOMPARE(first.value("http_status").toInt(), 200);
        QCOMPARE(first.value("endpoint").toString(), QStringLiteral("127.0.0.1"));
        QCOMPARE(first.value("latency_ms"), first.value("elapsed_ms"));
        QVERIFY(first.value("latency_ms").toInt() >= 55);
        QVERIFY(first.value("checked_at_ms").toInteger() > 0);
        QVERIFY(first.value("handoff_ms").toInt(-1) >= 0);
        QVERIFY(first.value("send_ms").toInt(-1) >= 0);
        QVERIFY(first.value("receive_ms").toInt(-1) >= 0);
        QVERIFY(first.value("wait_ms").toInt(-1) >= 0);
        QCOMPARE(first.value("send_ms").toInt() + first.value("wait_ms").toInt() + first.value("receive_ms").toInt(),
                 first.value("latency_ms").toInt());

        url.setPath("/api/");
        probe.request(url);
        QTRY_COMPARE(results.count(), 2);
        QVERIFY(results.last().first().toJsonObject().value("ok").toBool());
        QCOMPARE(service.sockets, 1);
        QCOMPARE(service.requests.size(), 2);
        for (const auto& request : service.requests) {
            QVERIFY(request.startsWith("GET /api/health HTTP/"));
            QVERIFY(!request.contains("private"));
            QVERIFY(!request.toLower().contains("cookie:"));
            QVERIFY(!request.toLower().contains("authorization:"));
        }
    }

    void outageAndRecoveryReplacePreviousReading() {
        LocalService service;
        QVERIFY(service.server.listen(QHostAddress::LocalHost));
        service.serve = [&service](QTcpSocket* socket) {
            if (service.requests.size() == 2)
                socket->write("HTTP/1.1 503 Unavailable\r\nContent-Length: 7\r\nRetry-After: 300\r\n"
                              "X-Poll-Interval: 120\r\nConnection: close\r\n\r\nprivate");
            else
                LocalService::success(socket);
        };
        HealthProbe probe;
        QSignalSpy results(&probe, &HealthProbe::completed);
        probe.request(service.base());
        QTRY_COMPARE(results.count(), 1);
        QVERIFY(results.first().first().toJsonObject().value("ok").toBool());
        probe.request(service.base());
        QTRY_COMPARE(results.count(), 2);
        const auto failed = results.last().first().toJsonObject();
        QVERIFY(!failed.value("ok").toBool());
        QCOMPARE(failed.value("latency_ms").toInt(), -1);
        QVERIFY(failed.value("elapsed_ms").toInt(-1) >= 0);
        QCOMPARE(failed.value("error").toString(), QStringLiteral("HTTP 503"));
        QCOMPARE(results.last().at(1).toByteArray(), QByteArray("120"));
        QCOMPARE(results.last().at(2).toByteArray(), QByteArray("300"));
        QVERIFY(!ApiHealthText::tooltip(failed).contains("private"));
        QCOMPARE(ApiHealthText::label(failed), QStringLiteral("API LAT: ERR"));
        probe.request(service.base());
        QTRY_COMPARE(results.count(), 3);
        QVERIFY(results.last().first().toJsonObject().value("ok").toBool());
    }

    void rejectsRedirectToDifferentOrigin() {
        LocalService other;
        LocalService service;
        QVERIFY(service.server.listen(QHostAddress::LocalHost));
        QVERIFY(other.server.listen(QHostAddress::LocalHost));
        other.serve = &LocalService::success;
        service.serve = [&other](QTcpSocket* socket) {
            socket->write("HTTP/1.1 302 Found\r\nContent-Length: 0\r\nLocation: " + other.base().toEncoded() +
                          "\r\n\r\n");
        };
        HealthProbe probe;
        QSignalSpy results(&probe, &HealthProbe::completed);
        probe.request(service.base());
        QTRY_COMPARE(results.count(), 1);
        QVERIFY(!results.first().first().toJsonObject().value("ok").toBool());
        QCOMPARE(other.sockets, 0);
    }

    void enforcesDeadlineDespiteIncomingBytes() {
        LocalService service;
        QVERIFY(service.server.listen(QHostAddress::LocalHost));
        service.serve = [](QTcpSocket* socket) {
            socket->write("HTTP/1.1 200 OK\r\nContent-Length: 500\r\n\r\n");
            auto* timer = new QTimer(socket);
            connect(timer, &QTimer::timeout, socket, [socket] { socket->write("."); });
            timer->start(200);
        };
        HealthProbe probe;
        QSignalSpy results(&probe, &HealthProbe::completed);
        probe.request(service.base());
        QTRY_COMPARE_WITH_TIMEOUT(results.count(), 1, HealthProbe::timeout_ms + 3000);
        const auto failed = results.first().first().toJsonObject();
        QVERIFY(!failed.value("ok").toBool());
        QCOMPARE(failed.value("latency_ms").toInt(), -1);
        QVERIFY(failed.value("elapsed_ms").toInt() >= HealthProbe::timeout_ms - 20);
        QVERIFY(failed.value("error").toString().contains("Timeout"));
    }

    void closingDuringProbeIsSafe() {
        LocalService service;
        QVERIFY(service.server.listen(QHostAddress::LocalHost));
        service.serve = [](QTcpSocket*) {};
        {
            HealthProbe probe;
            probe.request(service.base());
            QTRY_COMPARE(service.requests.size(), 1);
        }
        QTRY_COMPARE(service.server.findChild<QTcpSocket*>()->state(), QAbstractSocket::UnconnectedState);
    }

    void reportsRawDurationAndSeparateUiDelay() {
        QCOMPARE(ApiHealthText::label({}), QStringLiteral("API LAT: ---"));
        QJsonObject reading{{"ok", true}, {"latency_ms", 725}, {"endpoint", "api.fincept.in"}, {"handoff_ms", 84}};
        QCOMPARE(ApiHealthText::label(reading), QStringLiteral("API LAT: 725ms"));
        auto tip = ApiHealthText::tooltip(reading);
        QVERIFY(tip.contains("725 ms total"));
        QVERIFY(tip.contains("84 ms"));
        QVERIFY(tip.contains("broker confirmations"));
        QVERIFY(!tip.contains("Waiting for headers"));
        reading["send_ms"] = 42;
        reading["wait_ms"] = 682;
        reading["receive_ms"] = 1;
        tip = ApiHealthText::tooltip(reading);
        QVERIFY(tip.contains("42 ms"));
        QVERIFY(tip.contains("682 ms"));
        QVERIFY(tip.contains("1 ms"));
    }
};

QTEST_GUILESS_MAIN(HealthProbeTest)
#include "tst_health_probe.moc"
