#include "screens/investment_desk/ReplayReview.h"

#include "screens/investment_desk/DeskWidgets.h"
#include "ui/theme/Theme.h"

#include <QComboBox>
#include <QDateTime>
#include <QMap>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QSignalBlocker>

#include <algorithm>
#include <cmath>
#include <optional>

namespace fincept::screens {
namespace {
QString amount(const QJsonValue& value) {
    if (!value.isDouble())
        return QObject::tr("Unavailable");
    const double n = value.toDouble();
    return (n < 0 ? QStringLiteral("−$") : QStringLiteral("$")) + QString::number(std::abs(n), 'f', 2);
}
QString line_result(const QJsonObject& row) {
    const auto reason = row["reason"].toString();
    if (!reason.isEmpty())
        return row["status"].toString() + " · " + QString(reason).replace('_', ' ');
    if (!row["net_pnl"].isDouble())
        return QObject::tr("No completed exit");
    return QObject::tr("Closed  %1  ·  %2% on premium")
        .arg(amount(row["net_pnl"]), QString::number(row["trade_return_pct"].toDouble(), 'f', 2));
}
} // namespace

// Step curves mark realized, net outcomes after each scheduled decision.
// Skips leave realized cash unchanged. Do not extend through unresolved exits.
class DecisionChart final : public QWidget {
  public:
    explicit DecisionChart(QComboBox* index, QWidget* parent) : QWidget(parent), index_(index) {
        setMinimumHeight(126);
        setAccessibleName(tr("Cumulative net realized profit or loss by decision"));
        setCursor(Qt::PointingHandCursor);
        setToolTip(tr("Select a decision to inspect its information and costs. Lines stop at unresolved positions. A "
                      "flat step can mean a skipped signal."));
    }
    void load(const QVector<QPointF>& a, const QVector<QPointF>& b) {
        first_ = a;
        second_ = b;
        update();
    }

  protected:
    void mousePressEvent(QMouseEvent* e) override {
        if (e->button() != Qt::LeftButton || !index_->count())
            return;
        const auto r = plot();
        const int index = qRound((e->position().x() - r.left()) * index_->count() / qMax(1., r.width())) - 1;
        index_->setCurrentIndex(qBound(0, index, index_->count() - 1));
    }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.fillRect(rect(), QColor(ui::colors::BG_SURFACE()));
        if (index_->count() == 0)
            return;
        p.setRenderHint(QPainter::Antialiasing);
        const auto area = plot();
        const QColor base(ui::colors::CYAN()), flow(ui::colors::WARNING());
        double lo = 0, hi = 0;
        for (auto* series : {&first_, &second_})
            for (const auto& point : *series) {
                hi = std::max(hi, point.y());
                lo = std::min(lo, point.y());
            }
        if (hi == lo) {
            hi = 1;
            lo = -1;
        }
        const auto x = [&](double ordinal) { return area.left() + ordinal * area.width() / index_->count(); };
        const auto y = [&](double usd) { return area.bottom() - (usd - lo) * area.height() / (hi - lo); };
        const auto marker = x(index_->currentIndex() + 1);
        p.setPen(QPen(QColor(ui::colors::BORDER_BRIGHT()), 1, Qt::DotLine));
        p.drawLine(QPointF(marker, area.top()), QPointF(marker, area.bottom()));
        for (double level : {hi, 0.0, lo}) {
            if (level != 0 && std::abs(y(level) - y(0)) < 15)
                continue;
            const auto height = y(level);
            p.setPen(QPen(QColor(level == 0 ? ui::colors::BORDER_BRIGHT() : ui::colors::BORDER_DIM()), 1));
            p.drawLine(QPointF(area.left(), height), QPointF(area.right(), height));
            p.setPen(QColor(ui::colors::TEXT_SECONDARY()));
            p.drawText(QRectF(2, height - 10, area.left() - 9, 20), Qt::AlignRight | Qt::AlignVCenter, amount(level));
        }
        auto curve = [&](const QVector<QPointF>& data, const QColor& color, Qt::PenStyle style) {
            if (data.empty())
                return;
            QPainterPath path;
            double previous = 0;
            path.moveTo(x(0), y(0));
            for (const auto& point : data) {
                path.lineTo(x(point.x()), y(previous));
                path.lineTo(x(point.x()), y(point.y()));
                previous = point.y();
            }
            p.setPen(QPen(color, 2, style));
            p.drawPath(path);
            if (index_->currentIndex() >= 0 && index_->currentIndex() < data.size()) {
                p.setPen(Qt::NoPen);
                p.setBrush(color);
                p.drawEllipse(QPointF(marker, y(data[index_->currentIndex()].y())), 4., 4.);
                p.setBrush(Qt::NoBrush);
            }
        };
        curve(first_, base, Qt::SolidLine);
        curve(second_, flow, Qt::DashLine);
        p.setPen(base);
        p.drawText(QRectF(area.left(), 1, 150, 21), Qt::AlignVCenter, tr("━  Baseline"));
        p.setPen(flow);
        p.drawText(QRectF(area.left() + 153, 1, 190, 21), Qt::AlignVCenter, tr("┄  Flow filter"));
        p.setPen(QColor(ui::colors::TEXT_SECONDARY()));
        if (width() > 850)
            p.drawText(QRectF(0, 1, width() - 12, 21), Qt::AlignRight | Qt::AlignVCenter,
                       tr("Realized P/L after costs · USD · resets each split"));
        const int step = std::max(1, int(std::ceil(index_->count() * 150. / std::max(1., area.width()))));
        for (int i = index_->count() - 1; i >= 0; i -= step) {
            const auto label = index_->itemText(i).left(16).replace('T', ' ');
            p.drawText(QRectF(x(i + 1) - 156, area.bottom() + 7, 156, 20), Qt::AlignRight | Qt::AlignVCenter, label);
        }
    }

  private:
    QRectF plot() const { return QRectF(rect()).adjusted(101, 32, -20, -32); }
    QComboBox* index_;
    QVector<QPointF> first_, second_;
};

ReplayReview::ReplayReview(QWidget* parent) : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 5, 0, 2);
    summary_ = desk::table("replaySummary", this);
    summary_->setMaximumHeight(150);
    layout->addWidget(summary_);
    auto* actions = desk::toolbar(layout);
    split_ = new QComboBox(this);
    split_->setObjectName("replayPartition");
    split_->addItem(tr("Held-out test"), "test");
    split_->addItem(tr("Training"), "train");
    time_ = new QComboBox(this);
    time_->setObjectName("replayDecision");
    time_->setMinimumContentsLength(23);
    time_->setAccessibleName(tr("Decision time in UTC"));
    prev_ = desk::button(tr("Previous"), "replayPrevious", this);
    next_ = desk::button(tr("Next"), "replayNext", this);
    for (auto* w : QList<QWidget*>{split_, prev_, time_, next_})
        actions->addWidget(w);
    source_ = desk::label({}, this, "replayTimelineSource");
    source_->setWordWrap(false);
    actions->addWidget(source_);
    chart_ = new DecisionChart(time_, this);
    layout->addWidget(chart_, 1);
    observation_ = desk::label({}, this, "replayAtDecision");
    result_ = desk::label({}, this, "replayOutcome");
    layout->addWidget(observation_);
    layout->addWidget(result_);
    connect(split_, &QComboBox::currentIndexChanged, this, [this] { select_split(); });
    connect(time_, &QComboBox::currentIndexChanged, this, [this] { show_decision(); });
    connect(prev_, &QPushButton::clicked, this, [this] { time_->setCurrentIndex(time_->currentIndex() - 1); });
    connect(next_, &QPushButton::clicked, this, [this] { time_->setCurrentIndex(time_->currentIndex() + 1); });
    setEnabled(false);
}
void ReplayReview::load(const QJsonObject& result) {
    run_ = result;
    setEnabled(true);
    {
        const QSignalBlocker block(split_);
        split_->setCurrentIndex(0);
    }
    select_split();
}
void ReplayReview::select_decision(const QString& split, const QString& timestamp) {
    const int part = split_->findData(split);
    if (part < 0)
        return;
    split_->setCurrentIndex(part);
    const int i = time_->findData(timestamp);
    if (i >= 0)
        time_->setCurrentIndex(i);
}
void ReplayReview::select_split() {
    const QSignalBlocker block(time_);
    decisions_.clear();
    time_->clear();
    QMap<QString, Pair> timeline;
    for (const auto& group : {"trades", "skipped", "unresolved"}) {
        for (const auto event : run_[group].toArray()) {
            const auto row = event.toObject();
            if (row["split"].toString() != split_->currentData().toString())
                continue;
            auto& pair = timeline[row["decision_at"].toString()];
            if (row["variant"].toString() == "baseline")
                pair.baseline = row;
            if (row["variant"].toString() == "flow_filter")
                pair.filtered = row;
        }
    }
    QVector<QPointF> a, b;
    auto accumulate = [](const QJsonObject& row, QVector<QPointF>& series, int index) {
        if (row.isEmpty() || series.size() != index - 1)
            return;
        if (row["status"].toString() != "SKIPPED" && !row["net_pnl"].isDouble())
            return;
        series.append(QPointF(index, (series.isEmpty() ? 0 : series.last().y()) + row["net_pnl"].toDouble()));
    };
    for (auto it = timeline.cbegin(); it != timeline.cend(); ++it) {
        decisions_.append(it.value());
        time_->addItem(it.key(), it.key());
        accumulate(it->baseline, a, decisions_.size());
        accumulate(it->filtered, b, decisions_.size());
    }
    chart_->load(a, b);
    time_->setCurrentIndex(decisions_.isEmpty() ? -1 : 0);
    show_decision();
}
void ReplayReview::show_decision() {
    const int i = time_->currentIndex();
    prev_->setEnabled(i > 0);
    next_->setEnabled(i >= 0 && i + 1 < decisions_.size());
    chart_->update();
    if (i < 0 || i >= decisions_.size()) {
        source_->setText(tr("No decisions in this split."));
        observation_->clear();
        result_->clear();
        return;
    }
    source_->setText(tr("%1 / %2  ·  UTC  ·  US regular session  ·  %3")
                         .arg(i + 1)
                         .arg(decisions_.size())
                         .arg(run_["data_class"].toString()));
    const auto& pair = decisions_.at(i);
    const auto& row = pair.baseline;
    const auto value = [&](const QString& key) { return desk::display(row[key]); };
    const auto flow = row["flow_qualified"].isBool()
                          ? (row["flow_qualified"].toBool() ? tr("qualified") : tr("no qualifying alert"))
                          : tr("unknown coverage");
    QString info = tr("AT DECISION    SPY  %1 → %2 over 5 min  ·  Flow %3")
                       .arg(amount(row["reference_spot"]), amount(row["spot"]), flow);
    if (row["contract"].isString()) {
        info += tr("\n%1    Bid %2 × %3    Ask %4 × %5   ·   Quote %6   ·   Available %7")
                    .arg(value("contract"), amount(row["entry_bid"]), value("entry_bid_size"), amount(row["entry_ask"]),
                         value("entry_ask_size"), value("entry_quote_at"), value("entry_quote_known_at"));
    }
    if (!row["flow_evidence"].toArray().isEmpty()) {
        const auto alert = row["flow_evidence"].toArray().first().toObject();
        info +=
            tr("\nAlert %1    %2 premium   ·   Available %3")
                .arg(desk::display(alert["id"]), amount(alert["premium_usd"]), desk::display(alert["available_at"]));
    }
    observation_->setText(info);
    QString result = tr("OUTCOME    Baseline  %1     /     Flow filter  %2")
                         .arg(line_result(pair.baseline), line_result(pair.filtered));
    if (row["net_pnl"].isDouble())
        result += tr("\nEntry %1  ·  Exit %2 at %3  ·  Fees %4  ·  Slippage %5 and half-spreads %6 already reflected "
                     "in fills")
                      .arg(amount(row["entry_price"]), amount(row["exit_price"]), value("planned_exit_at"),
                           amount(row["commissions_usd"]), amount(row["slippage_usd"]),
                           amount(row["spread_cost_vs_mid_usd"]));
    result_->setText(result);
}
} // namespace fincept::screens
