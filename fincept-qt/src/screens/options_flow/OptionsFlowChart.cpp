#include "screens/options_flow/OptionsFlowChart.h"

#include "ui/charts/ChartAxisTicks.h"
#include "ui/charts/ChartKit.h"
#include "ui/charts/ChartRanges.h"
#include "ui/charts/TimeSeriesChart.h"
#include "ui/theme/Theme.h"

#include <QKeyEvent>
#include <QLabel>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QStackedWidget>
#include <QTimeZone>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>

namespace fincept::screens {
namespace {

using quantdata::AnalyticsKind;
using quantdata::StrikeExposure;

QString dollars(double value, int decimals = 2) {
    if (!std::isfinite(value))
        return QStringLiteral("—");
    return (value < 0 ? QStringLiteral("−$") : QStringLiteral("$")) +
           QLocale().toString(std::abs(value), 'f', decimals);
}

QString compact_dollars(double value) {
    if (!std::isfinite(value))
        return QStringLiteral("—");
    return (value < 0 ? QStringLiteral("−$") : QStringLiteral("$")) +
           ui::chartkit::format_compact(std::abs(value), std::abs(value) >= 1000 ? 1 : 2);
}

QString bucket_label(double ms) {
    static const QTimeZone eastern("America/New_York");
    return QDateTime::fromMSecsSinceEpoch(qRound64(ms), eastern).toString(QStringLiteral("HH:mm"));
}

} // namespace

// The strike axis is continuous: a missing interval occupies its true price width, and spot can
// fall between two strikes. A categorical bar chart would distort both relationships.
class GammaStrikePlot final : public QWidget {
  public:
    explicit GammaStrikePlot(QWidget* parent) : QWidget(parent) {
        setObjectName(QStringLiteral("flowGammaPlot"));
        setAccessibleName(tr("Open-interest net gamma exposure by strike"));
        setMouseTracking(true);
        setFocusPolicy(Qt::StrongFocus);
        connect(&ui::ThemeManager::instance(), &ui::ThemeManager::theme_changed, this, qOverload<>(&QWidget::update));
    }

    void set_data(const QVector<StrikeExposure>& strikes, std::optional<double> spot) {
        strikes_ = strikes;
        spot_ = spot;
        selected_ = -1;
        interval_ = std::numeric_limits<double>::infinity();
        lo_ = strikes_.first().strike;
        hi_ = strikes_.last().strike;
        for (int i = 1; i < strikes_.size(); ++i) {
            const double gap = strikes_[i].strike - strikes_[i - 1].strike;
            if (gap > 0)
                interval_ = std::min(interval_, gap);
        }
        if (!std::isfinite(interval_))
            interval_ = std::max(0.01, std::abs(lo_) * 0.01);
        if (spot_) {
            lo_ = std::min(lo_, *spot_);
            hi_ = std::max(hi_, *spot_);
        }
        lo_ -= interval_ * .55;
        hi_ += interval_ * .55;
        update();
    }

    void select(int index) {
        if (selected_ != index) {
            selected_ = index;
            update();
        }
    }

    std::function<void(int)> strike_hovered;

  protected:
    void mouseMoveEvent(QMouseEvent* event) override {
        if (!plot_.contains(event->position()) || strikes_.isEmpty() || !strike_hovered)
            return;
        const double strike = lo_ + (event->position().x() - plot_.left()) * (hi_ - lo_) / plot_.width();
        auto it = std::lower_bound(strikes_.cbegin(), strikes_.cend(), strike,
                                   [](const StrikeExposure& s, double x) { return s.strike < x; });
        if (it != strikes_.cbegin() && (it == strikes_.cend() || strike - (it - 1)->strike < it->strike - strike))
            --it;
        strike_hovered(static_cast<int>(it - strikes_.cbegin()));
    }

    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.fillRect(rect(), QColor(ui::colors::BG_SURFACE()));
        if (strikes_.isEmpty())
            return;

        p.setFont(ui::chartkit::axis_font());
        const QFontMetrics fm(p.font());
        const int line = fm.height();
        qreal legend_x = 10;
        const auto legend_item = [&](const QString& label, QColor c) {
            p.fillRect(QRectF(legend_x, 4 + line / 2. - 4, 8, 8), c);
            p.setPen(QColor(ui::colors::TEXT_SECONDARY()));
            p.drawText(QRectF(legend_x + 12, 4, fm.horizontalAdvance(label) + 2, line),
                       Qt::AlignLeft | Qt::AlignVCenter, label);
            legend_x += fm.horizontalAdvance(label) + 30;
        };
        legend_item(tr("Positive gamma"), QColor(ui::colors::POSITIVE()));
        legend_item(tr("Negative gamma"), QColor(ui::colors::NEGATIVE()));
        ui::chart_ranges::Extent exposure;
        exposure.take(0.0);
        for (const auto& strike : strikes_)
            exposure.take(*strike.gex);
        const double span = exposure.hi - exposure.lo;
        const double pad = span > 0 ? span * .09 : 1.0;
        const double low = exposure.lo - pad, high = exposure.hi + pad;
        const auto yticks = ui::chart_ticks::nice_ticks(low, high, std::clamp(height() / (line * 3), 3, 9));
        int y_label = 0;
        for (double y : yticks.values)
            y_label = std::max(y_label, fm.horizontalAdvance(compact_dollars(y)));
        const qreal left = y_label + 15;
        plot_ = QRectF(left, line * 3.4, width() - left - 15, height() - line * 5.9);
        if (plot_.width() <= 10 || plot_.height() <= 10)
            return;

        const auto x_at = [this](double strike) { return plot_.left() + (strike - lo_) * plot_.width() / (hi_ - lo_); };
        const auto y_at = [&](double value) { return plot_.bottom() - (value - low) * plot_.height() / (high - low); };
        for (double y : yticks.values) {
            const auto py = y_at(y);
            p.setPen(QColor(ui::colors::BORDER_DIM()));
            p.drawLine(QPointF(plot_.left(), py), QPointF(plot_.right(), py));
            p.setPen(QColor(ui::colors::TEXT_SECONDARY()));
            p.drawText(QRectF(0, py - line / 2.0, left - 6, line), Qt::AlignRight | Qt::AlignVCenter,
                       compact_dollars(y));
        }
        const auto xticks = ui::chart_ticks::nice_ticks(
            lo_, hi_,
            std::clamp(int(plot_.width()) / std::max(70, fm.horizontalAdvance(QStringLiteral("00000.00")) + 12), 2,
                       12));
        qreal last_right = -1;
        for (double strike : xticks.values) {
            const QString label = QLocale().toString(strike, 'f', xticks.decimals);
            const qreal w = fm.horizontalAdvance(label) + 4;
            const qreal x = std::clamp(x_at(strike) - w / 2.0, 0.0, std::max(0.0, width() - w));
            if (x < last_right + 2)
                continue;
            p.setPen(QColor(ui::colors::TEXT_SECONDARY()));
            p.drawText(QRectF(x, plot_.bottom() + 3, w, line), Qt::AlignCenter, label);
            last_right = x + w;
        }

        const qreal baseline = y_at(0);
        const qreal bar_w = std::clamp(interval_ * plot_.width() / (hi_ - lo_) * .72, 1.0, 48.0);
        p.save();
        p.setClipRect(plot_);
        for (int i = 0; i < strikes_.size(); ++i) {
            const auto& strike = strikes_[i];
            const qreal y = y_at(*strike.gex);
            const QRectF bar(x_at(strike.strike) - bar_w / 2, std::min(y, baseline), bar_w,
                             std::max(1.0, std::abs(y - baseline)));
            p.fillRect(bar, *strike.gex >= 0 ? QColor(ui::colors::POSITIVE()) : QColor(ui::colors::NEGATIVE()));
            if (i == selected_) {
                p.setPen(QPen(QColor(ui::colors::TEXT_PRIMARY()), 1.5));
                p.drawRect(bar);
            }
        }
        p.setPen(QColor(ui::colors::TEXT_TERTIARY()));
        p.drawLine(QPointF(plot_.left(), baseline), QPointF(plot_.right(), baseline));
        p.restore();
        if (spot_) {
            const auto x = x_at(*spot_);
            const QString tag = tr("GEX ref. %1").arg(dollars(*spot_));
            const qreal w = fm.horizontalAdvance(tag) + 12;
            const qreal label_x = std::clamp(x - w / 2.0, 0.0, std::max(0.0, width() - w));
            const QRectF box(label_x, line + 8, w, line + 4);
            p.setPen(QPen(QColor(ui::colors::WARNING()), 1.5, Qt::DashLine));
            p.drawLine(QPointF(x, box.bottom()), QPointF(x, plot_.bottom()));
            p.fillRect(box, QColor(ui::colors::BG_RAISED()));
            p.setPen(QColor(ui::colors::WARNING()));
            p.drawText(box, Qt::AlignCenter, tag);
        }
        p.setPen(QColor(ui::colors::TEXT_SECONDARY()));
        p.drawText(QRectF(plot_.left(), height() - line - 3, plot_.width(), line), Qt::AlignCenter, tr("Strike (USD)"));
    }

  private:
    QVector<StrikeExposure> strikes_;
    std::optional<double> spot_;
    double lo_ = 0, hi_ = 1, interval_ = 1;
    QRectF plot_;
    int selected_ = -1;
};

OptionsFlowChart::OptionsFlowChart(QWidget* parent) : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(5);
    heading_ = new QLabel(this);
    heading_->setObjectName(QStringLiteral("flowChartHeader"));
    heading_->setTextFormat(Qt::PlainText);
    heading_->setWordWrap(true);
    layout->addWidget(heading_);
    axes_ = new QLabel(this);
    axes_->setTextFormat(Qt::PlainText);
    axes_->setWordWrap(true);
    layout->addWidget(axes_);

    stack_ = new QStackedWidget(this);
    gamma_ = new GammaStrikePlot(stack_);
    drift_ = new ui::TimeSeriesChart(stack_);
    drift_->setObjectName(QStringLiteral("flowDriftPlot"));
    drift_->setAccessibleName(tr("Cumulative net call and put premium over time"));
    drift_->setFocusPolicy(Qt::StrongFocus);
    drift_->set_show_legend(true);
    drift_->set_show_mode_buttons(false);
    drift_->set_tick_time_formatter(bucket_label);
    drift_->set_time_formatter([](double ms) { return tr("%1 ET · minute starts").arg(bucket_label(ms)); });
    drift_->set_value_formatter(ui::TimeSeriesChart::Axis::Left, compact_dollars);
    drift_->set_value_formatter(ui::TimeSeriesChart::Axis::Right, [](double value) { return dollars(value); });
    message_ = new QLabel(stack_);
    message_->setObjectName(QStringLiteral("flowChartMessage"));
    message_->setTextFormat(Qt::PlainText);
    message_->setWordWrap(true);
    message_->setAlignment(Qt::AlignCenter);
    stack_->addWidget(gamma_);
    stack_->addWidget(drift_);
    stack_->addWidget(message_);
    layout->addWidget(stack_, 1);
    readout_ = new QLabel(this);
    readout_->setObjectName(QStringLiteral("flowChartReadout"));
    readout_->setTextFormat(Qt::PlainText);
    readout_->setWordWrap(true);
    readout_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(readout_);

    gamma_->installEventFilter(this);
    drift_->installEventFilter(this);
    gamma_->strike_hovered = [this](int index) { select_point(index); };
    connect(drift_, &ui::TimeSeriesChart::crosshair_moved, this, [this](double ms) {
        if (page_.drift.isEmpty() || !std::isfinite(ms))
            return;
        auto it =
            std::upper_bound(page_.drift.cbegin(), page_.drift.cend(), ms,
                             [](double x, const quantdata::DriftPoint& p) { return x < p.time.toMSecsSinceEpoch(); });
        if (it != page_.drift.cbegin())
            select_point(static_cast<int>(it - page_.drift.cbegin() - 1));
    });
}

void OptionsFlowChart::show_message(const QString& message) {
    page_ = {};
    selected_ = -1;
    drift_->clear();
    heading_->clear();
    axes_->clear();
    readout_->clear();
    message_->setText(message);
    stack_->setCurrentWidget(message_);
}

void OptionsFlowChart::show_page(AnalyticsKind kind, const quantdata::AnalyticsPage& page) {
    kind_ = kind;
    page_ = page;
    selected_ = -1;
    if (kind_ == AnalyticsKind::Gamma) {
        page_.strikes.removeIf(
            [](const StrikeExposure& s) { return !s.gex || !std::isfinite(*s.gex) || !std::isfinite(s.strike); });
        if (page_.strikes.isEmpty()) {
            show_message(tr("No gamma exposure was reported for this ticker and expiration."));
            return;
        }
        show_gamma();
    } else {
        if (page_.drift.isEmpty()) {
            show_message(tr("No net premium was reported for this ticker and session."));
            return;
        }
        show_drift();
    }
    const auto price = page_.spot ? dollars(*page_.spot) : tr("unavailable");
    heading_->setText(
        (kind_ == AnalyticsKind::Gamma ? tr("%1   ·   GEX reference price %2") : tr("%1   ·   Last minute close %2"))
            .arg(page_.ticker, price));
}

void OptionsFlowChart::show_gamma() {
    std::sort(page_.strikes.begin(), page_.strikes.end(),
              [](const auto& a, const auto& b) { return a.strike < b.strike; });
    gamma_->set_data(page_.strikes, page_.spot);
    gamma_->setAccessibleDescription(
        tr("%1, %2 strikes. Signed open-interest net gamma in USD per 1% price move. Use the left and "
           "right arrow keys to inspect strikes.")
            .arg(page_.ticker)
            .arg(page_.strikes.size()));
    axes_->setText(tr("Open-interest net gamma   ·   USD per 1% underlying move   ·   Index reference prices use the "
                      "at-the-money strike."));
    stack_->setCurrentWidget(gamma_);
    int initial = 0;
    if (page_.spot) {
        auto it = std::min_element(page_.strikes.cbegin(), page_.strikes.cend(), [this](const auto& a, const auto& b) {
            return std::abs(a.strike - *page_.spot) < std::abs(b.strike - *page_.spot);
        });
        initial = static_cast<int>(it - page_.strikes.cbegin());
    }
    select_point(initial);
}

void OptionsFlowChart::show_drift() {
    drift_->clear();
    drift_->set_title(tr("Net Premium"));
    using Chart = ui::TimeSeriesChart;
    Chart::SeriesSpec calls, puts, spot;
    calls.name = tr("Calls (USD)");
    calls.color = Chart::ColorRole::Accent;
    puts.name = tr("Puts (USD)");
    puts.color = Chart::ColorRole::Palette;
    puts.palette_index = 3;
    spot.name = tr("Minute close (USD)");
    spot.color = Chart::ColorRole::Warning;
    spot.axis = Chart::Axis::Right;
    spot.dashed = true;
    calls.rebase = puts.rebase = spot.rebase = false;
    bool has_price = false;
    ui::chart_ranges::Extent premium;
    premium.take(0.0);
    const double unavailable = std::numeric_limits<double>::quiet_NaN();
    constexpr double minute_ms = 60.0 * 1000.0;
    for (const auto& bucket : page_.drift) {
        const auto x = static_cast<double>(bucket.time.toMSecsSinceEpoch());
        if (!calls.points.isEmpty() && x - calls.points.last().x() > minute_ms) {
            const QPointF gap(calls.points.last().x() + minute_ms, unavailable);
            calls.points.append(gap);
            puts.points.append(gap);
            spot.points.append(gap);
        }
        premium.take(bucket.calls);
        premium.take(bucket.puts);
        calls.points.append(QPointF(x, bucket.calls));
        puts.points.append(QPointF(x, bucket.puts));
        const double price = bucket.spot.value_or(unavailable);
        spot.points.append(QPointF(x, price));
        has_price |= std::isfinite(price);
    }
    drift_->add_series(calls);
    drift_->add_series(puts);
    if (has_price)
        drift_->add_series(spot);
    const double pad = std::max(0.01, (premium.hi - premium.lo) * 0.07);
    drift_->set_y_range(0, Chart::Axis::Left, premium.lo - pad, premium.hi + pad);
    drift_->add_hline(0, tr("Zero net premium"), Chart::ColorRole::Muted);
    axes_->setText(has_price ? tr("Cumulative net premium (USD, left)   ·   Minute close (USD, right)   ·   "
                                  "Ask-side minus bid-side by minute (ET)")
                             : tr("Cumulative net premium (USD)   ·   Ask-side minus bid-side by minute (ET)"));
    drift_->setAccessibleDescription(tr("%1, %2 one-minute ticks. Cumulative call and put net premium in USD. Use "
                                        "the left and right arrow keys to inspect.")
                                         .arg(page_.ticker)
                                         .arg(page_.drift.size()));
    stack_->setCurrentWidget(drift_);
    select_point(static_cast<int>(page_.drift.size()) - 1);
}

void OptionsFlowChart::select_point(int index) {
    const qsizetype count = kind_ == AnalyticsKind::Gamma ? page_.strikes.size() : page_.drift.size();
    if (index == selected_ || index < 0 || index >= count)
        return;
    selected_ = index;
    if (kind_ == AnalyticsKind::Gamma) {
        const auto& s = page_.strikes[index];
        gamma_->select(index);
        const bool fractional_cent = std::abs(s.strike * 100.0 - std::round(s.strike * 100.0)) > 1e-8;
        readout_->setText(tr("Strike %1   ·   Net gamma %2 per 1% move")
                              .arg(dollars(s.strike, fractional_cent ? 3 : 2), dollars(*s.gex)));
    } else {
        const auto& p = page_.drift[index];
        readout_->setText(tr("%1 ET   ·   Calls %2   ·   Puts %3   ·   Minute close %4")
                              .arg(bucket_label(p.time.toMSecsSinceEpoch()), dollars(p.calls), dollars(p.puts),
                                   p.spot ? dollars(*p.spot) : QStringLiteral("—")));
    }
}

bool OptionsFlowChart::eventFilter(QObject* watched, QEvent* event) {
    if ((watched != gamma_ && watched != drift_) || event->type() != QEvent::KeyPress)
        return QWidget::eventFilter(watched, event);
    const int count = kind_ == AnalyticsKind::Gamma ? page_.strikes.size() : page_.drift.size();
    if (!count)
        return false;
    int index = selected_;
    switch (static_cast<QKeyEvent*>(event)->key()) {
        case Qt::Key_Left:
            --index;
            break;
        case Qt::Key_Right:
            ++index;
            break;
        case Qt::Key_Home:
            index = 0;
            break;
        case Qt::Key_End:
            index = count - 1;
            break;
        default:
            return false;
    }
    select_point(std::clamp(index, 0, count - 1));
    if (kind_ == AnalyticsKind::Drift)
        drift_->set_linked_crosshair(page_.drift[selected_].time.toMSecsSinceEpoch());
    return true;
}

} // namespace fincept::screens
