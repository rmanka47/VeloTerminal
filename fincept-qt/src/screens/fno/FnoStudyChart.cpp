#include "screens/fno/FnoStudyChart.h"

#include "services/equity/EquityTechnicalMath.h"
#include "ui/theme/Theme.h"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QListWidget>
#include <QLocale>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QSpinBox>
#include <QTimeZone>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <limits>

namespace fincept::screens::fno {
using services::HistoryPoint;
namespace {
const QTimeZone market_zone("America/New_York");
QString price(double value) {
    return QLocale().toString(value, 'f', 2);
}
QString level_price(double value) {
    // Preserve fractional option strikes, including the OCC thousandth, in chart labels and tooltips.
    const double thousandths = std::round(value * 1000.);
    return QLocale().toString(value, 'f', std::abs(thousandths - std::round(value * 100.) * 10.) > .5 ? 3 : 2);
}
QString signed_value(double value) {
    return (value > 0 ? QStringLiteral("+") : QString()) + price(value);
}

QDateTime local_time(qint64 epoch) {
    return QDateTime::fromSecsSinceEpoch(epoch, market_zone);
}

} // namespace

void FnoStudyChart::paintEvent(QPaintEvent*) {
    using namespace ui;
    QPainter p(this);
    p.fillRect(rect(), QColor(colors::BG_SURFACE()));
    p.setFont(fonts::font());
    const QFontMetrics fm(p.font());
    if (bars_.isEmpty()) {
        p.setPen(QColor(colors::TEXT_SECONDARY()));
        p.drawText(rect(), Qt::AlignCenter, tr("No five-minute prices for this session"));
        return;
    }
    const int axis = fm.horizontalAdvance(price(bars_.last().close)) + 15;
    const int legend = levels_.isEmpty() ? 12
                                         : fm.horizontalAdvance(projected_ ? QStringLiteral("K 12,345.00 → 12,345.00")
                                                                           : QStringLiteral("K 12,345.00")) +
                                               14;
    const bool percent = has_pane(Pane::Percent), macd = has_pane(Pane::Macd);
    const int lower_height = std::max(78, fm.height() * 4 + 8);
    const int price_legend = has_pane(Pane::Price) ? fm.height() + 2 : 0;
    const QRectF plot(axis, 12 + price_legend, width() - axis - legend,
                      height() - fm.height() - 28 - price_legend - (int(percent) + int(macd)) * lower_height);
    if (plot.width() < 30 || plot.height() < 25)
        return;
    double low = std::numeric_limits<double>::max(), high = 0;
    for (const auto& b : bars_) {
        low = std::min(low, b.low);
        high = std::max(high, b.high);
    }
    for (auto i = levels_.cbegin(); i != levels_.cend(); ++i) {
        const double level = i.key() / 1000.0 + basis_;
        low = std::min(low, level);
        high = std::max(high, level);
    }
    for (const auto& line : lines_) {
        if (line.pane != Pane::Price)
            continue;
        for (double v : line.values) {
            if (std::isfinite(v)) {
                low = std::min(low, v);
                high = std::max(high, v);
            }
        }
    }
    const double pad = std::max((high - low) * .08, std::max(.01, high * .00003));
    high += pad;
    low -= pad;
    const auto y = [&](double v) { return plot.bottom() - (v - low) * plot.height() / (high - low); };
    for (int i = 0; i <= 4; ++i) {
        const double v = low + (high - low) * i / 4.0;
        p.setPen(QColor(colors::BORDER_DIM()));
        p.drawLine(QPointF(plot.left(), y(v)), QPointF(plot.right(), y(v)));
        p.setPen(QColor(colors::TEXT_SECONDARY()));
        p.drawText(QRectF(0, y(v) - fm.height() / 2., axis - 6, fm.height()), Qt::AlignRight | Qt::AlignVCenter,
                   price(v));
    }
    const qint64 first = bars_.first().timestamp, last = bars_.last().timestamp;
    const auto x = [&](qint64 t) {
        return plot.left() + (double(t - first) + 150) * plot.width() / (last - first + 300);
    };
    const double w = std::clamp(190 * plot.width() / (last - first + 300), 1., 10.);
    for (const auto& b : bars_) {
        const auto c = QColor(b.close >= b.open ? colors::POSITIVE() : colors::NEGATIVE());
        p.setPen(c);
        p.drawLine(QPointF(x(b.timestamp), y(b.high)), QPointF(x(b.timestamp), y(b.low)));
        p.fillRect(QRectF(x(b.timestamp) - w / 2, y(std::max(b.open, b.close)), w,
                          std::max(1., std::abs(y(b.open) - y(b.close)))),
                   c);
    }
    const auto draw_lines = [&](Pane pane, const QRectF& area, double lo, double hi) {
        p.save();
        p.setClipRect(area.adjusted(-1, -1, 1, 1));
        p.setRenderHint(QPainter::Antialiasing);
        const auto ordinate = [&](double v) { return area.bottom() - (v - lo) * area.height() / (hi - lo); };
        for (const auto& line : lines_) {
            if (line.pane != pane)
                continue;
            QPainterPath path;
            bool connected = false;
            p.setPen(QPen(ui::colors::chart_color(line.color_slot), 1.7, line.style));
            for (int i = 0; i < line.values.size(); ++i) {
                const double v = line.values[i];
                if (!std::isfinite(v)) {
                    connected = false;
                    continue;
                }
                const QPointF point(x(bars_[i].timestamp), ordinate(v));
                if (line.histogram) {
                    QColor fill = ui::colors::chart_color(line.color_slot);
                    fill.setAlpha(95);
                    p.fillRect(QRectF(point.x() - w / 2, std::min(point.y(), ordinate(0)), w,
                                      std::max(1., std::abs(point.y() - ordinate(0)))),
                               fill);
                } else if (connected && bars_[i].timestamp - bars_[i - 1].timestamp == 300)
                    path.lineTo(point);
                else {
                    path.moveTo(point);
                    p.drawPoint(point);
                }
                connected = true;
            }
            p.drawPath(path);
        }
        p.restore();
    };
    const auto draw_legend = [&](Pane pane, double top) {
        double left = plot.left();
        for (const auto& study : studies_) {
            const auto id = study.label();
            const auto first_line = std::find_if(lines_.cbegin(), lines_.cend(), [&](const Line& line) {
                return line.pane == pane && !line.histogram &&
                       (line.label == id || line.label.startsWith(id + QLatin1Char(' ')));
            });
            if (first_line == lines_.cend())
                continue;
            const auto value = first_line->values.isEmpty() || !std::isfinite(first_line->values.last())
                                   ? tr("warming up")
                                   : price(first_line->values.last());
            const QString text = first_line->label + QStringLiteral(" · ") + value;
            const double available = width() - left - 5;
            if (available < fm.horizontalAdvance(QStringLiteral("…")))
                break;
            const QString visible = fm.elidedText(text, Qt::ElideRight, int(available));
            p.setPen(ui::colors::chart_color(study.color_slot));
            p.drawText(QRectF(left, top, available, fm.height()), Qt::AlignVCenter, visible);
            left += fm.horizontalAdvance(visible) + 14;
        }
    };
    if (price_legend) {
        draw_legend(Pane::Price, 3);
        draw_lines(Pane::Price, plot, low, high);
    }
    // Pack labels separately from their true strike coordinates so tightly clustered nodes remain legible.
    double next_label = plot.top();
    int remaining = levels_.size();
    for (auto i = levels_.cend(); i != levels_.cbegin(); --remaining) {
        --i;
        const double strike = i.key() / 1000.0, target = strike + basis_;
        const QColor c(i.value() > 0 ? colors::POSITIVE() : colors::NEGATIVE());
        p.setPen(QPen(c, 1, Qt::DashLine));
        p.drawLine(QPointF(plot.left(), y(target)), QPointF(plot.right(), y(target)));
        p.setPen(c);
        const double label = std::clamp(y(target) - fm.height() / 2., next_label,
                                        std::max(next_label, plot.bottom() - remaining * fm.height()));
        p.drawLine(QPointF(plot.right(), y(target)), QPointF(plot.right() + 5, label + fm.height() / 2.));
        const QString name = projected_ ? tr("K %1 → %2").arg(level_price(strike), level_price(target))
                                        : tr("K %1").arg(level_price(strike));
        p.drawText(QRectF(plot.right() + 7, label, legend - 7, fm.height()), Qt::AlignVCenter, name);
        next_label = label + fm.height();
    }
    double next_top = plot.bottom() + 3;
    for (Pane pane : {Pane::Percent, Pane::Macd}) {
        if (!has_pane(pane))
            continue;
        draw_legend(pane, next_top);
        const QRectF area(plot.left(), next_top + fm.height() + 2, plot.width(), lower_height - fm.height() - 8);
        double lo = 0, hi = 100;
        if (pane == Pane::Macd) {
            double magnitude = .01;
            for (const auto& line : lines_) {
                if (line.pane != pane)
                    continue;
                for (double v : line.values) {
                    if (std::isfinite(v))
                        magnitude = std::max(magnitude, std::abs(v));
                }
            }
            hi = magnitude * 1.05;
            lo = -hi;
        }
        for (double v : {lo, pane == Pane::Percent ? 50.0 : 0.0, hi}) {
            const double y_tick = area.bottom() - (v - lo) * area.height() / (hi - lo);
            p.setPen(QColor(colors::BORDER_DIM()));
            p.drawLine(QPointF(area.left(), y_tick), QPointF(area.right(), y_tick));
            p.setPen(QColor(colors::TEXT_SECONDARY()));
            p.drawText(QRectF(0, y_tick - fm.height() / 2., axis - 6, fm.height()), Qt::AlignRight | Qt::AlignVCenter,
                       pane == Pane::Percent ? QString::number(v, 'f', 0) : price(v));
        }
        draw_lines(pane, area, lo, hi);
        next_top += lower_height;
    }
    p.setPen(QColor(colors::TEXT_SECONDARY()));
    const auto first_label = local_time(first).toString(QStringLiteral("HH:mm 'ET'"));
    const auto last_label = local_time(last).toString(QStringLiteral("HH:mm 'ET'"));
    const QRectF times(plot.left(), next_top + 1, plot.width(), fm.height());
    p.drawText(times, Qt::AlignLeft | Qt::AlignVCenter, first_label);
    p.drawText(times, Qt::AlignRight | Qt::AlignVCenter, last_label);
}

FnoStudyChart::FnoStudyChart(bool sample, QWidget* parent) : QWidget(parent), sample_(sample) {
    setObjectName(QStringLiteral("fnoNodeCandles"));
    setAccessibleName(tr("Underlying price candles, chart indicators and option strike levels"));
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    rebuild();
}

QString FnoStudyChart::Study::label() const {
    if (kind == QStringLiteral("MACD"))
        return QStringLiteral("MACD (12, 26, 9)");
    if (kind == QStringLiteral("BB"))
        return QStringLiteral("BB (%1, 2σ)").arg(period);
    if (kind == QStringLiteral("STOCH"))
        return QStringLiteral("STOCH (%1, 3, 3)").arg(period);
    return QStringLiteral("%1 (%2)").arg(kind).arg(period);
}

void FnoStudyChart::edit_indicators() {
    if (dialog_) {
        dialog_->raise();
        dialog_->activateWindow();
        return;
    }
    auto* dialog = new QDialog(this);
    dialog_ = dialog;
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setObjectName(QStringLiteral("fnoStudyDialog"));
    dialog->setWindowTitle(tr("Chart indicators"));
    auto* layout = new QVBoxLayout(dialog);
    auto* source = new QLabel(
        tr("Velo calculates these studies from the selected instrument’s five-minute candles for this session."),
        dialog);
    source->setWordWrap(true);
    layout->addWidget(source);
    auto* form = new QFormLayout;
    auto* types = new QComboBox(dialog);
    types->setObjectName(QStringLiteral("fnoStudyType"));
    types->addItem(tr("Simple moving average (SMA)"), "SMA");
    types->addItem(tr("Exponential moving average (EMA)"), "EMA");
    types->addItem(tr("Weighted moving average (WMA)"), "WMA");
    types->addItem(tr("Hull moving average (HMA)"), "HMA");
    types->addItem(tr("Bollinger Bands"), "BB");
    types->addItem(tr("Relative strength index (RSI)"), "RSI");
    types->addItem(tr("Stochastic oscillator"), "STOCH");
    types->addItem(tr("MACD"), "MACD");
    form->addRow(tr("Indicator"), types);
    auto* period = new QSpinBox(dialog);
    period->setObjectName(QStringLiteral("fnoStudyPeriod"));
    period->setRange(2, 500);
    period->setValue(20);
    form->addRow(tr("Lookback (bars)"), period);
    layout->addLayout(form);
    auto* detail = new QLabel(dialog);
    detail->setWordWrap(true);
    layout->addWidget(detail);
    const auto update_type = [=] {
        const auto kind = types->currentData().toString();
        period->setEnabled(kind != "MACD");
        period->setValue(kind == "RSI" || kind == "STOCH" ? 14 : 20);
        if (kind == "MACD")
            detail->setText(tr("Separate pane • 12- and 26-bar EMAs, 9-bar signal, and histogram."));
        else if (kind == "BB")
            detail->setText(tr("Price overlay • average and bands at two standard deviations."));
        else if (kind == "STOCH")
            detail->setText(tr("0–100 pane • %K and %D with 3-bar smoothing."));
        else if (kind == "RSI")
            detail->setText(tr("0–100 pane • Wilder’s relative strength index."));
        else
            detail->setText(tr("Price overlay • calculated from closing prices."));
    };
    connect(types, &QComboBox::currentIndexChanged, dialog, update_type);
    update_type();
    auto* add = new QPushButton(tr("Add to chart"), dialog);
    add->setObjectName(QStringLiteral("fnoStudyApply"));
    layout->addWidget(add);
    auto* active_label = new QLabel(tr("On this chart"), dialog);
    auto* active = new QListWidget(dialog);
    active_label->setBuddy(active);
    active->setObjectName(QStringLiteral("fnoActiveStudies"));
    active->setAccessibleName(active_label->text());
    layout->addWidget(active_label);
    layout->addWidget(active);
    auto* remove = new QPushButton(tr("Remove selected"), dialog);
    remove->setObjectName(QStringLiteral("fnoStudyRemove"));
    remove->setEnabled(false);
    layout->addWidget(remove);
    auto* close = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    layout->addWidget(close);
    connect(close, &QDialogButtonBox::rejected, dialog, &QDialog::reject);

    const auto append = [active](const Study& study) {
        auto* item = new QListWidgetItem(study.label(), active);
        QPixmap swatch(14, 6);
        swatch.fill(ui::colors::chart_color(study.color_slot));
        item->setIcon(QIcon(swatch));
    };
    for (const auto& study : studies_)
        append(study);
    connect(active, &QListWidget::currentRowChanged, dialog, [remove](int row) { remove->setEnabled(row >= 0); });
    connect(add, &QPushButton::clicked, dialog, [=, this] {
        const QString kind = types->currentData().toString();
        const int n = kind == "MACD" ? 12 : period->value();
        for (int i = 0; i < studies_.size(); ++i) {
            if (studies_[i].kind == kind && studies_[i].period == n) {
                active->setCurrentRow(i);
                return;
            }
        }
        const Study study{kind, n, next_color_};
        next_color_ = (next_color_ + 1) % ui::colors::chart_color_count();
        studies_.append(study);
        append(study);
        active->setCurrentRow(studies_.size() - 1);
        rebuild();
    });
    connect(remove, &QPushButton::clicked, dialog, [=, this] {
        const int i = active->currentRow();
        if (i < 0)
            return;
        studies_.removeAt(i);
        delete active->takeItem(i);
        rebuild();
    });
    dialog->resize(395, 370);
    dialog->show();
}

void FnoStudyChart::set_series(const QVector<HistoryPoint>& bars, const QMap<qint64, double>& levels, double basis,
                               bool projected) {
    bars_ = bars;
    levels_ = levels;
    basis_ = basis;
    projected_ = projected;
    rebuild();
}

bool FnoStudyChart::has_pane(Pane pane) const {
    return std::any_of(lines_.cbegin(), lines_.cend(), [pane](const Line& line) { return line.pane == pane; });
}

void FnoStudyChart::rebuild() {
    namespace math = services::equity::tmath;
    lines_.clear();
    math::Bars inputs;
    if (!studies_.isEmpty()) {
        for (const auto& bar : bars_) {
            inputs.close.append(bar.close);
            inputs.high.append(bar.high);
            inputs.low.append(bar.low);
        }
    }
    for (const auto& study : studies_) {
        const auto add = [&](QVector<double> values, Pane pane, QString component = {},
                             Qt::PenStyle style = Qt::SolidLine, bool histogram = false) {
            const QString label = component.isEmpty() ? study.label() : study.label() + QLatin1Char(' ') + component;
            lines_.append({label, std::move(values), study.color_slot, pane, style, histogram});
        };
        if (study.kind == "SMA")
            add(math::sma(inputs.close, study.period), Pane::Price);
        else if (study.kind == "EMA")
            add(math::ema(inputs.close, study.period), Pane::Price);
        else if (study.kind == "WMA")
            add(math::wma(inputs.close, study.period), Pane::Price);
        else if (study.kind == "HMA")
            add(math::hma(inputs.close, study.period), Pane::Price);
        else if (study.kind == "BB") {
            auto bands = math::bollinger(inputs.close, study.period);
            add(std::move(bands.mid), Pane::Price, tr("middle"), Qt::DashLine);
            add(std::move(bands.upper), Pane::Price, tr("upper"));
            add(std::move(bands.lower), Pane::Price, tr("lower"));
        } else if (study.kind == "RSI")
            add(math::rsi(inputs.close, study.period), Pane::Percent);
        else if (study.kind == "STOCH") {
            auto stoch = math::stochastic(inputs, study.period);
            add(std::move(stoch.k), Pane::Percent, QStringLiteral("%K"));
            add(std::move(stoch.d), Pane::Percent, QStringLiteral("%D"), Qt::DashLine);
        } else if (study.kind == "MACD") {
            auto macd = math::macd(inputs.close);
            add(std::move(macd.hist), Pane::Macd, tr("histogram"), Qt::SolidLine, true);
            add(std::move(macd.line), Pane::Macd, tr("line"));
            add(std::move(macd.signal), Pane::Macd, tr("signal"), Qt::DashLine);
        }
    }
    QStringList summary;
    for (auto i = levels_.cbegin(); i != levels_.cend(); ++i) {
        const double strike = i.key() / 1000.0;
        summary << tr("Strike %1, chart level %2, net GEX %3 USD per 1% move")
                       .arg(level_price(strike), level_price(strike + basis_), signed_value(i.value()));
    }
    for (const auto& line : lines_) {
        const QString reading = line.values.isEmpty() || !std::isfinite(line.values.last()) ? tr("needs more candles")
                                                                                            : price(line.values.last());
        summary << tr("%1 = %2").arg(line.label, reading);
    }
    const int extra_height = (has_pane(Pane::Price) ? fontMetrics().height() : 0) +
                             78 * (int(has_pane(Pane::Percent)) + int(has_pane(Pane::Macd)));
    setMinimumHeight(163 + extra_height);
    setMaximumHeight((sample_ ? 320 : 215) + extra_height);
    setAccessibleDescription(
        tr("%1 five-minute candles. %2").arg(bars_.size()).arg(summary.join(QStringLiteral(". "))));
    setToolTip(summary.join(QLatin1Char('\n')));
    update();
}

} // namespace fincept::screens::fno
