#include "services/unusual_whales/StreamProtocol.h"

#include <QtTest>

namespace ws = fincept::unusualwhales::stream;
class TestWhaleStream final : public QObject {
    Q_OBJECT
  private slots:
    void channel_scope() {
        QCOMPARE(ws::channels().size(), 49);
        QCOMPARE(ws::resolve("price:TICKER", " spy "), "price:SPY");
        QCOMPARE(ws::resolve("futures:TICKER", "ESZ6"), "futures:ESZ6");
        QCOMPARE(ws::resolve("sec:filings", "SPY"), "sec:filings");
        QCOMPARE(ws::resolve("futures_blocks:SYMBOL", "SR3:GN"), "futures_blocks:SR3:GN");
        QCOMPARE(ws::resolve("futures_blocks:SYMBOL", "Sr3:GN"), "futures_blocks:Sr3:GN");
        QVERIFY(ws::resolve("futures:TICKER", "SPY").isEmpty());
        QVERIFY(ws::resolve("net_flow:TICKER", "").isEmpty());
        QVERIFY(ws::resolve("option_trades:TICKER", "SPY:QQQ").isEmpty());
        QVERIFY(ws::resolve("not_documented", "SPY").isEmpty());
    }
    void messages_are_scoped() {
        QCOMPARE(QJsonDocument::fromJson(ws::join("futures:ESZ6")).object().value("msg_type").toString(), "join");
        QCOMPARE(ws::decode(R"(["price:SPY",{"status":"ok","response":{}}])", "price:SPY").kind, ws::Kind::Joined);
        QCOMPARE(ws::decode(R"(["price:SPY",{"status":"error","response":{}}])", "price:SPY").kind, ws::Kind::Rejected);
        QCOMPARE(ws::decode(R"(["price:SPY",{"price":633.5}])", "price:QQQ").kind, ws::Kind::Ignore);
        QCOMPARE(ws::decode("bad", "price:SPY").kind, ws::Kind::Ignore);
        const auto tick = ws::decode(R"(["price:SPY",{"price":633.5}])", "price:SPY");
        QCOMPARE(tick.kind, ws::Kind::Event);
        QCOMPARE(tick.payload.toObject().value("price").toDouble(), 633.5);
    }
};
QTEST_APPLESS_MAIN(TestWhaleStream)
#include "tst_unusual_whales_stream.moc"
