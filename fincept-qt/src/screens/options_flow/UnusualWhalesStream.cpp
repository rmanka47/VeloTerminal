#include "screens/options_flow/UnusualWhalesStream.h"

#include "services/quant_data/QuantDataClient.h"
#include "services/unusual_whales/MarketDataSnapshot.h"
#include "services/unusual_whales/StreamProtocol.h"
#include "storage/secure/SecureStorage.h"

#include <QComboBox>
#include <QDateTime>
#include <QHeaderView>
#include <QHideEvent>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <utility>
#ifdef HAS_QT_WEBSOCKETS
#    include <QNetworkRequest>
#    include <QUrlQuery>
#    include <QWebSocket>
#endif

namespace fincept::screens {
namespace protocol = unusualwhales::stream;
namespace {
QString field(const QJsonObject& data, const QStringList& keys) {
    for (const auto& key : keys) {
        const auto v = data.value(key);
        if (v.isString() && !v.toString().isEmpty())
            return v.toString().left(120);
        if (v.isDouble())
            return QString::number(v.toDouble(), 'g', 14);
    }
    return {};
}
} // namespace

UnusualWhalesStream::UnusualWhalesStream(QWidget* parent) : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
    auto* controls = new QHBoxLayout;
    channel_ = new QComboBox(this);
    channel_->setAccessibleName(tr("Unusual Whales stream channel"));
    channel_->addItems(protocol::channels());
    symbol_ = new QLineEdit(QStringLiteral("SPY"), this);
    symbol_->setAccessibleName(tr("Stream ticker or dated futures contract"));
    symbol_->setMaxLength(40);
    symbol_->setMaximumWidth(125);
    start_ = new QPushButton(this);
    start_->setObjectName("uwStreamStart");
    stop_ = new QPushButton(tr("Disconnect"), this);
    controls->addWidget(new QLabel(tr("Channel"), this));
    controls->addWidget(channel_);
    controls->addWidget(symbol_);
    controls->addWidget(start_);
    controls->addWidget(stop_);
    controls->addStretch();
    layout->addLayout(controls);
    status_ = new QLabel(this);
    status_->setWordWrap(true);
    status_->setTextFormat(Qt::PlainText);
    layout->addWidget(status_);
    auto* split = new QSplitter(Qt::Vertical, this);
    feed_ = new QTreeWidget(split);
    feed_->setObjectName("uwStreamEvents");
    feed_->setRootIsDecorated(false);
    feed_->setUniformRowHeights(true);
    feed_->setHeaderLabels({tr("Received (UTC)"), tr("Instrument"), tr("Event fields")});
    feed_->header()->resizeSection(0, 135);
    feed_->header()->resizeSection(1, 140);
    detail_ = new QPlainTextEdit(split);
    detail_->setReadOnly(true);
    detail_->setAccessibleName(tr("Selected stream message"));
    split->addWidget(feed_);
    split->addWidget(detail_);
    split->setStretchFactor(0, 3);
    split->setStretchFactor(1, 1);
    layout->addWidget(split, 1);
    count_ = new QLabel(this);
    layout->addWidget(count_);
    flush_ = new QTimer(this);
    flush_->setInterval(200);
    deadline_ = new QTimer(this);
    deadline_->setSingleShot(true);
    deadline_->setInterval(18000);
    connect(deadline_, &QTimer::timeout, this,
            [this] { finish(tr("Connection or channel join timed out. Check the network and your API plan.")); });
    connect(flush_, &QTimer::timeout, this, &UnusualWhalesStream::flush_events);
    connect(channel_, &QComboBox::currentTextChanged, this, [this](const QString& channel) {
        const bool contract = channel.startsWith(QLatin1String("futures"));
        if (contract != showing_futures_) {
            QSignalBlocker guard(symbol_);
            (showing_futures_ ? last_contract_ : last_ticker_) = symbol_->text();
            symbol_->setText(contract ? last_contract_ : last_ticker_);
            showing_futures_ = contract;
        }
        reset();
    });
    connect(symbol_, &QLineEdit::textChanged, this, [this] { reset(); });
    connect(start_, &QPushButton::clicked, this, &UnusualWhalesStream::start);
    connect(stop_, &QPushButton::clicked, this, &UnusualWhalesStream::stop);
    connect(feed_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* row) {
        detail_->setPlainText(row ? row->data(0, Qt::UserRole).toString() : QString());
    });
    reset();
}

void UnusualWhalesStream::update_controls() {
    const bool active = socket_ != nullptr;
    const bool scoped = protocol::needs_symbol(channel_->currentText());
    symbol_->setVisible(scoped);
    symbol_->setPlaceholderText(channel_->currentText().startsWith("future") ? tr("e.g. ESZ6") : tr("e.g. SPY"));
    start_->setText(live_ ? tr("Connect") : tr("Show sample events"));
    start_->setProperty("fincept_agent_risk", live_ ? QStringLiteral("spend") : QString());
    start_->setEnabled(!active && (!live_ || has_key_) &&
                       !protocol::resolve(channel_->currentText(), symbol_->text()).isEmpty());
    stop_->setEnabled(active);
}

void UnusualWhalesStream::set_source(bool live, bool has_key) {
    if (live != live_ || has_key != has_key_) {
        live_ = live;
        has_key_ = has_key;
        reset();
    }
}

void UnusualWhalesStream::finish(const QString& message) {
    deadline_->stop();
    flush_->stop();
#ifdef HAS_QT_WEBSOCKETS
    if (socket_) {
        auto* closing = socket_;
        socket_ = nullptr;
        closing->disconnect(this);
        closing->abort();
        closing->deleteLater();
    }
#endif
    pending_.clear();
    active_channel_.clear();
    status_->setText(message);
    emit session_ended();
    update_controls();
}
void UnusualWhalesStream::stop() {
    if (socket_)
        finish(tr("Disconnected. Connect to start a new session."));
}
void UnusualWhalesStream::hideEvent(QHideEvent* e) {
    stop();
    QWidget::hideEvent(e);
}
void UnusualWhalesStream::reset() {
    finish(live_ ? (has_key_ ? tr("Connect to one provider channel. Streaming generally requires Advanced access. CME "
                                  "channels have separate entitlements.")
                             : tr("Save an Unusual Whales API key to connect."))
                 : tr("Offline sample. Flow alerts, ticker option trades and ticker price have example events."));
    received_ = clipped_ = 0;
    feed_->clear();
    detail_->clear();
    count_->clear();
}
void UnusualWhalesStream::start() {
    reset();
    active_channel_ = protocol::resolve(channel_->currentText(), symbol_->text());
    if (active_channel_.isEmpty())
        return;
    if (!live_) {
        example();
        return;
    }
#ifdef HAS_QT_WEBSOCKETS
    const auto& credentials = SecureStorage::instance();
    const auto key = SecureStorage::instance().read(services::QuantDataClient::credential_name());
    if (!key.found() || key.value.trimmed().isEmpty()) {
        finish(tr("The Unusual Whales key is unavailable. Check API key settings."));
        return;
    }
    key_generation_ = credentials.generation();
    QUrl url(QStringLiteral("wss://api.unusualwhales.com/socket"));
    QUrlQuery params;
    params.addQueryItem(QStringLiteral("token"), key.value);
    url.setQuery(params);
    QNetworkRequest req(url);
    req.setRawHeader("User-Agent", "VeloTerminal/4.8.0");
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    socket_ = new QWebSocket(QString(), QWebSocketProtocol::VersionLatest, this);
    socket_->setMaxAllowedIncomingFrameSize(2 * 1024 * 1024);
    socket_->setMaxAllowedIncomingMessageSize(2 * 1024 * 1024);
    connect(socket_, &QWebSocket::connected, this,
            [this] { socket_->sendTextMessage(QString::fromUtf8(protocol::join(active_channel_))); });
    connect(socket_, &QWebSocket::textMessageReceived, this, [this](const QString& msg) {
        const auto frame = protocol::decode(msg.toUtf8(), active_channel_);
        if (frame.kind == protocol::Kind::Rejected) {
            finish(tr("Unusual Whales declined this channel. Check the symbol and stream entitlement."));
            return;
        }
        if (frame.kind == protocol::Kind::Joined) {
            deadline_->stop();
            status_->setText(tr("Subscribed to %1. Waiting for provider events.").arg(active_channel_));
        }
        if (frame.kind == protocol::Kind::Event) {
            deadline_->stop();
            append_event(frame.payload);
        }
    });
    connect(socket_, &QWebSocket::disconnected, this,
            [this] { finish(tr("Provider connection closed. Reconnect when ready.")); });
    connect(socket_, &QWebSocket::errorOccurred, this, [this](QAbstractSocket::SocketError) {
        finish(tr("Connection failed. Check your network, API token and streaming permissions."));
    });
    socket_->open(req);
    if (socket_) {
        deadline_->start();
        flush_->start();
        status_->setText(tr("Connecting to Unusual Whales…"));
    }
    update_controls();
#else
    finish(tr("This build does not include Qt WebSockets."));
#endif
}

void UnusualWhalesStream::append_event(const QJsonValue& payload) {
    ++received_;
    received_time_ = QDateTime::currentDateTimeUtc();
    // A channel without a source clock has unverified observation age.
    const auto item = payload.toObject();
    observed_time_ = marketdesk::instant(item.value("executed_at"));
    if (!observed_time_.isValid())
        observed_time_ = marketdesk::instant(item.value("created_at"));
    // Keep a short, bounded visual tail even on the all-market options tape.
    if (pending_.size() >= 40) {
        pending_.removeFirst();
        ++clipped_;
    }
    const auto doc = payload.isArray() ? QJsonDocument(payload.toArray()) : QJsonDocument(payload.toObject());
    auto raw = doc.toJson(QJsonDocument::Compact);
    if (raw.size() > 24 * 1024) {
        const auto keys = payload.toObject().keys();
        QJsonObject truncated{{"velo_preview", tr("Large event: first fields shown")}, {"message_bytes", raw.size()}};
        for (const QString& key : keys.mid(0, 12)) {
            const auto v = payload.toObject().value(key);
            if (v.isDouble() || v.isBool() || v.isNull())
                truncated.insert(key, v);
            else if (v.isString())
                truncated.insert(key, v.toString().left(250));
        }
        if (payload.isArray())
            truncated.insert("records", payload.toArray().size());
        raw = QJsonDocument(truncated).toJson(QJsonDocument::Compact);
    }
    pending_.append({QDateTime::currentDateTimeUtc().toString("HH:mm:ss.zzz"), raw});
}

void UnusualWhalesStream::flush_events() {
    if (socket_ && SecureStorage::instance().generation() != key_generation_) {
        finish(tr("Credentials changed. Reconnect to use the current key."));
        return;
    }
    if (pending_.isEmpty())
        return;
    const bool follow = !feed_->currentItem();
    for (const auto& item : std::as_const(pending_)) {
        const auto doc = QJsonDocument::fromJson(item.second);
        const auto obj = doc.object();
        const auto symbol = field(obj, {"ticker", "underlying_symbol", "symbol", "sym", "contract", "option_chain"});
        QStringList values;
        for (const auto& key : QStringList{"rule_name", "price", "size", "qty", "action", "total_premium", "headline",
                                           "status", "net_call_premium", "net_put_premium"}) {
            const auto val = field(obj, {key});
            if (!val.isEmpty())
                values << key + " " + val;
        }
        if (values.isEmpty())
            values << (doc.isArray() ? tr("%1 records").arg(doc.array().size()) : obj.keys().mid(0, 8).join(", "));
        auto* row = new QTreeWidgetItem({item.first, symbol, values.join(QStringLiteral("  ·  "))});
        row->setData(0, Qt::UserRole, QString::fromUtf8(doc.toJson(QJsonDocument::Indented)));
        feed_->insertTopLevelItem(0, row);
        if (feed_->topLevelItemCount() > 100)
            delete feed_->takeTopLevelItem(100);
    }
    pending_.clear();
    if (follow)
        feed_->setCurrentItem(feed_->topLevelItem(0));
    emit latest_event(observed_time_, received_time_);
    count_->setText(tr("%1 events received · %2 recent rows retained · %3 skipped during bursts")
                        .arg(received_)
                        .arg(feed_->topLevelItemCount())
                        .arg(clipped_));
    if (socket_)
        status_->setText(tr("Receiving %1 from Unusual Whales").arg(active_channel_));
}
void UnusualWhalesStream::example() {
    const QString channel = channel_->currentText();
    if (channel != "flow-alerts" && channel != "option_trades:TICKER" && channel != "price:TICKER") {
        status_->setText(
            tr("This channel has no offline fixture. Try flow-alerts, option_trades:TICKER or price:TICKER."));
        return;
    }
    for (int i = 0; i < 3; ++i) {
        const QString ticker = channel == "flow-alerts" ? QStringLiteral("SPY") : symbol_->text().trimmed().toUpper();
        QJsonObject obj{{"ticker", ticker}};
        if (channel == "flow-alerts") {
            obj.insert("rule_name", "RepeatedHits");
            obj.insert("total_size", 100 + i * 10);
            obj.insert("total_premium", 36000 + i * 3600);
        } else if (channel.startsWith("price"))
            obj.insert("price", 597.25 + i * .10);
        else {
            obj.insert("price", 3.6 + i * .05);
            obj.insert("size", 10 + i);
        }
        append_event(obj);
    }
    flush_events();
    status_->setText(tr("Three fictional sample events · %1").arg(active_channel_));
}
} // namespace fincept::screens
