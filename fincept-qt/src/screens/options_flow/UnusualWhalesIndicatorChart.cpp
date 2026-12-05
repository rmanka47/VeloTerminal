#include "screens/options_flow/UnusualWhalesIndicatorChart.h"

#include "services/quant_data/QuantDataClient.h"
#include "storage/secure/SecureStorage.h"
#include "ui/charts/TimeSeriesChart.h"

#include <QComboBox>
#include <QDateEdit>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QScrollArea>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSplitter>
#include <QTimeZone>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace fincept::screens {
namespace {

using Chart = ui::TimeSeriesChart;

const uwstudies::Study* study(const QString& id) {
    const auto& all = uwstudies::registry();
    const auto it = std::find_if(all.begin(), all.end(), [&](const auto& s) { return s.id == id; });
    return it == all.end() ? nullptr : &*it;
}

const uwindicators::IndicatorSpec* technical(const QString& id) {
    const auto& all = uwindicators::registry();
    const auto it = std::find_if(all.begin(), all.end(), [&](const auto& s) { return s.function == id; });
    return it == all.end() ? nullptr : &*it;
}

const QTimeZone& eastern() {
    static const QTimeZone zone("America/New_York");
    return zone;
}

uwstudies::Result as_study(const uwindicators::Result& result) {
    uwstudies::Result converted;
    converted.error = result.error;
    for (const auto& s : result.series)
        converted.series.append({s.name, s.points});
    return converted;
}

QString technical_label(const uwindicators::IndicatorSpec& spec) {
    if (spec.label.compare(spec.function, Qt::CaseInsensitive) == 0 ||
        spec.label.contains(QStringLiteral("(") + spec.function + QStringLiteral(")"), Qt::CaseInsensitive))
        return spec.label;
    return QStringLiteral("%1  ·  %2").arg(spec.function, spec.label);
}

} // namespace

UnusualWhalesIndicatorChart::UnusualWhalesIndicatorChart(QWidget* parent)
    : QWidget(parent), client_(new services::QuantDataClient(this)) {
    setObjectName(QStringLiteral("uwIndicatorChart"));
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(4, 4, 4, 4);
    auto* toolbar = new QHBoxLayout;
    const auto field = [this, toolbar](const QString& name, QWidget* control) {
        auto* label = new QLabel(name, this);
        label->setBuddy(control);
        toolbar->addWidget(label);
        toolbar->addWidget(control);
    };
    ticker_ = new QLineEdit(QStringLiteral("SPY"), this);
    ticker_->setObjectName(QStringLiteral("uwIndicatorTicker"));
    ticker_->setMaxLength(32);
    ticker_->setMaximumWidth(95);
    field(tr("Ticker"), ticker_);
    interval_ = new QComboBox(this);
    interval_->setObjectName(QStringLiteral("uwIndicatorInterval"));
    interval_->addItems(uwindicators::intervals());
    interval_->setCurrentText(QStringLiteral("5min"));
    field(tr("Interval"), interval_);
    session_ = new QDateEdit(this);
    session_->setObjectName(QStringLiteral("uwIndicatorSession"));
    session_->setCalendarPopup(true);
    session_->setDisplayFormat(QStringLiteral("yyyy-MM-dd"));
    const auto today = quantdata::today_eastern();
    session_->setMaximumDate(today);
    session_->setDate(today.dayOfWeek() > 5 ? today.addDays(5 - today.dayOfWeek()) : today);
    session_->setToolTip(tr(
        "US Eastern session for intraday charts and end date for historical price. Basic API history is two years."));
    field(tr("Session (ET)"), session_);
    toolbar->addStretch();
    load_ = new QPushButton(tr("Load chart"), this);
    load_->setObjectName(QStringLiteral("uwLoadIndicatorChart"));
    load_->setProperty("fincept_agent_risk", QStringLiteral("spend"));
    toolbar->addWidget(load_);
    root->addLayout(toolbar);

    auto* splitter = new QSplitter(Qt::Horizontal, this);
    splitter->setChildrenCollapsible(false);
    auto* sidebar = new QWidget(splitter);
    auto* side = new QVBoxLayout(sidebar);
    side->setContentsMargins(0, 0, 4, 0);
    auto* add = new QPushButton(tr("+ Add indicator"), sidebar);
    add->setObjectName(QStringLiteral("uwAddIndicator"));
    side->addWidget(add);
    layers_list_ = new QListWidget(sidebar);
    layers_list_->setObjectName(QStringLiteral("uwIndicatorLayers"));
    layers_list_->setAccessibleName(tr("Indicators on this chart. Uncheck to hide a study."));
    layers_list_->setWordWrap(true);
    layers_list_->setTextElideMode(Qt::ElideNone);
    layers_list_->setSpacing(3);
    side->addWidget(layers_list_, 1);
    remove_ = new QPushButton(tr("Remove selected"), sidebar);
    remove_->setObjectName(QStringLiteral("uwRemoveIndicator"));
    side->addWidget(remove_);
    auto* scroll = new QScrollArea(splitter);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    plot_ = new Chart(scroll);
    plot_->setObjectName(QStringLiteral("uwIndicatorPlot"));
    plot_->setAccessibleName(tr("Underlying close price and selected indicators"));
    plot_->set_show_mode_buttons(false);
    plot_->set_utc(true);
    scroll->setWidget(plot_);
    splitter->addWidget(sidebar);
    splitter->addWidget(scroll);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({200, 900});
    root->addWidget(splitter, 1);
    status_ = new QLabel(this);
    status_->setObjectName(QStringLiteral("uwIndicatorStatus"));
    status_->setTextFormat(Qt::PlainText);
    status_->setWordWrap(true);
    status_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    root->addWidget(status_);

    connect(ticker_, &QLineEdit::textChanged, this, &UnusualWhalesIndicatorChart::change_context);
    connect(interval_, &QComboBox::currentIndexChanged, this, &UnusualWhalesIndicatorChart::change_context);
    connect(session_, &QDateEdit::dateChanged, this, &UnusualWhalesIndicatorChart::change_context);
    connect(add, &QPushButton::clicked, this, &UnusualWhalesIndicatorChart::choose_indicator);
    connect(load_, &QPushButton::clicked, this, &UnusualWhalesIndicatorChart::load);
    connect(layers_list_, &QListWidget::currentRowChanged, this, [this](int row) { remove_->setEnabled(row >= 0); });
    connect(layers_list_, &QListWidget::itemChanged, this, [this](QListWidgetItem* item) {
        const int row = layers_list_->row(item);
        if (row < 0 || row >= layers_.size())
            return;
        const bool visible = item->checkState() == Qt::Checked;
        if (layers_.at(row).visible != visible) {
            cancel();
            layers_[row].visible = visible;
            render();
        }
    });
    connect(remove_, &QPushButton::clicked, this, [this] {
        const int row = layers_list_->currentRow();
        if (row < 0 || row >= layers_.size())
            return;
        cancel();
        layers_.removeAt(row);
        delete layers_list_->takeItem(row);
        render();
    });
    connect(client_, &services::QuantDataClient::research_received, this,
            [this](const QJsonObject& payload) { receive(payload, {}); });
    connect(client_, &services::QuantDataClient::request_failed, this,
            [this](const QString& error) { receive({}, error); });

    layers_.append(Layer{.id = QStringLiteral("gex_oi"), .options = true});
    layers_.append(Layer{.id = QStringLiteral("net_premium"), .options = true});
    change_context();
}

void UnusualWhalesIndicatorChart::set_source(bool live, bool has_key) {
    const quint64 generation = live ? SecureStorage::instance().generation() : 0;
    if (live_ == live && has_key_ == has_key && generation == credential_generation_)
        return;
    live_ = live;
    has_key_ = has_key;
    credential_generation_ = generation;
    {
        const QSignalBlocker block(session_);
        const auto today = quantdata::today_eastern();
        session_->setDateRange(live ? today.addYears(-2) : QDate(1900, 1, 1), today);
    }
    change_context();
}

void UnusualWhalesIndicatorChart::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (live_ && credential_generation_ != SecureStorage::instance().generation()) {
        const auto key = client_->has_api_key();
        set_source(true, key.is_ok() && key.value());
    }
}

void UnusualWhalesIndicatorChart::set_ticker(const QString& ticker) {
    ticker_->setText(ticker.trimmed().toUpper());
}

uwindicators::Query UnusualWhalesIndicatorChart::technical_query(const Layer& layer) const {
    return {.ticker = ticker_->text().trimmed().toUpper(),
            .function = layer.id,
            .interval = interval_->currentText(),
            .period = layer.period,
            .series = layer.series,
            .session = session_->date()};
}

uwstudies::Query UnusualWhalesIndicatorChart::options_query(const Layer& layer) const {
    return {layer.id, ticker_->text().trimmed().toUpper(), session_->date()};
}

QString UnusualWhalesIndicatorChart::layer_name(const Layer& layer) const {
    if (layer.options) {
        if (const auto* s = study(layer.id))
            return s->name;
        return layer.id;
    }
    const auto* s = technical(layer.id);
    QStringList parameters;
    if (s && s->uses_period)
        parameters.append(QString::number(layer.period));
    if (s && s->uses_series)
        parameters.append(layer.series);
    return parameters.isEmpty() ? layer.id : QStringLiteral("%1 (%2)").arg(layer.id, parameters.join(", "));
}

QString UnusualWhalesIndicatorChart::issue(const Layer& layer) const {
    if (layer.options) {
        if (!uwindicators::is_intraday(interval_->currentText()))
            return tr("Choose an intraday interval for this session study.");
        return uwstudies::validate(options_query(layer));
    }
    return uwindicators::validate(technical_query(layer));
}

void UnusualWhalesIndicatorChart::load_sample(Layer& layer) {
    if (const QString problem = issue(layer); !problem.isEmpty()) {
        layer.data = {};
        return;
    }
    layer.data = layer.options ? uwstudies::sample(options_query(layer))
                               : as_study(uwindicators::sample(technical_query(layer)));
}

void UnusualWhalesIndicatorChart::change_context() {
    cancel();
    price_ = {};
    for (auto& layer : layers_) {
        layer.data = {};
        if (!live_)
            load_sample(layer);
    }
    if (!live_)
        price_ = uwindicators::sample_price(technical_query({.id = QStringLiteral("SMA")}));
    plot_->reset_x_range();
    render();
}

void UnusualWhalesIndicatorChart::choose_indicator() {
    auto* dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setObjectName(QStringLiteral("uwIndicatorPicker"));
    dialog->setWindowTitle(tr("Add indicator"));
    dialog->resize(520, 535);
    auto* layout = new QVBoxLayout(dialog);
    auto* search = new QLineEdit(dialog);
    search->setObjectName(QStringLiteral("uwIndicatorSearch"));
    search->setAccessibleName(tr("Search options studies and technical indicators"));
    search->setPlaceholderText(tr("Search gamma, Market Tide, RSI, Bollinger…"));
    search->setClearButtonEnabled(true);
    layout->addWidget(search);
    auto* choices = new QListWidget(dialog);
    choices->setObjectName(QStringLiteral("uwIndicatorChoices"));
    choices->setAccessibleName(tr("Available indicators"));
    layout->addWidget(choices, 1);
    auto* detail = new QLabel(dialog);
    detail->setTextFormat(Qt::PlainText);
    detail->setWordWrap(true);
    layout->addWidget(detail);

    auto* parameters = new QFormLayout;
    auto* period = new QSpinBox(dialog);
    period->setObjectName(QStringLiteral("uwIndicatorPeriod"));
    period->setRange(1, 10000);
    period->setValue(14);
    parameters->addRow(tr("Period (bars)"), period);
    auto* source = new QComboBox(dialog);
    source->setObjectName(QStringLiteral("uwIndicatorSeries"));
    source->addItems({"close", "open", "high", "low"});
    parameters->addRow(tr("Price input"), source);
    layout->addLayout(parameters);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, dialog);
    auto* confirm = buttons->addButton(tr("Add to chart"), QDialogButtonBox::AcceptRole);
    confirm->setObjectName(QStringLiteral("uwConfirmIndicator"));
    confirm->setDefault(true);
    layout->addWidget(buttons);

    const auto selection = [choices, period, source] {
        const auto* item = choices->currentItem();
        Layer layer;
        if (item) {
            layer.id = item->data(Qt::UserRole).toString();
            layer.options = item->data(Qt::UserRole + 1).toBool();
        }
        if (const auto* s = technical(layer.id)) {
            if (s->uses_period)
                layer.period = period->value();
            if (s->uses_series)
                layer.series = source->currentText();
        }
        return layer;
    };
    const auto update = [=, this] {
        const auto layer = selection();
        const auto* s = technical(layer.id);
        const auto* o = study(layer.id);
        parameters->setRowVisible(period, s && s->uses_period);
        parameters->setRowVisible(source, s && s->uses_series);
        period->setEnabled(live_);
        source->setEnabled(live_);
        QStringList info;
        if (o)
            info << QStringLiteral("%1  ·  %2").arg(o->scope, o->price_overlay ? tr("Price overlay") : o->unit);
        else if (s) {
            info << QStringLiteral("%1  ·  %2").arg(s->label, s->overlay ? tr("Price overlay") : s->unit);
            if (!live_ && (s->uses_period || s->uses_series))
                info << tr("The fictional sample uses the settings shown. Choose Unusual Whales to customize.");
        }
        const bool exists = std::any_of(layers_.begin(), layers_.end(), [&](const auto& existing) {
            return existing.id == layer.id && existing.period == layer.period && existing.series == layer.series;
        });
        const QString problem = layer.id.isEmpty() ? tr("Select an indicator.") : issue(layer);
        if (!problem.isEmpty())
            info << problem;
        else if (exists)
            info << tr("Already on this chart.");
        detail->setText(info.join('\n'));
        confirm->setEnabled(!exists && problem.isEmpty());
    };
    const auto refill = [=, this](const QString& search_text) {
        const QSignalBlocker block(choices);
        choices->clear();
        const QString term = search_text.trimmed();
        const auto add_group = [choices](const QString& name) {
            auto* heading = new QListWidgetItem(name, choices);
            heading->setFlags(Qt::NoItemFlags);
            auto font = heading->font();
            font.setBold(true);
            heading->setFont(font);
        };
        const auto add_choice = [choices](const QString& text, const QString& id, bool options) {
            auto* item = new QListWidgetItem(text, choices);
            item->setData(Qt::UserRole, id);
            item->setData(Qt::UserRole + 1, options);
        };
        bool have_options = false;
        for (const auto& s : uwstudies::registry()) {
            QString keywords = s.name + " " + s.scope + " " + s.id;
            if (s.price_overlay)
                keywords += tr(" gamma exposure call put walls flip magnet nodes");
            if (s.id == "net_premium")
                keywords += tr(" net drift calls puts");
            if (!keywords.contains(term, Qt::CaseInsensitive))
                continue;
            if (!have_options)
                add_group(tr("Options studies"));
            have_options = true;
            add_choice(s.name, s.id, true);
        }
        bool have_technical = false;
        for (const auto& s : uwindicators::registry()) {
            const QString name = technical_label(s);
            if (!name.contains(term, Qt::CaseInsensitive))
                continue;
            if (!have_technical)
                add_group(tr("Technical indicators"));
            have_technical = true;
            add_choice(name, s.function, false);
        }
        int first = -1;
        for (int row = 0; row < choices->count(); ++row) {
            const auto id = choices->item(row)->data(Qt::UserRole).toString();
            if (id.isEmpty())
                continue;
            if (first == -1)
                first = row;
            if (std::none_of(layers_.begin(), layers_.end(), [&](const auto& layer) { return layer.id == id; })) {
                first = row;
                break;
            }
        }
        choices->setCurrentRow(first);
        update();
    };
    connect(choices, &QListWidget::currentRowChanged, dialog, [update] { update(); });
    connect(source, &QComboBox::currentIndexChanged, dialog, [update] { update(); });
    connect(period, &QSpinBox::valueChanged, dialog, [update] { update(); });
    connect(search, &QLineEdit::textChanged, dialog, refill);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    connect(confirm, &QPushButton::clicked, dialog, [=, this] {
        auto layer = selection();
        if (!confirm->isEnabled() || !issue(layer).isEmpty())
            return;
        cancel();
        if (!live_)
            load_sample(layer);
        layers_.append(std::move(layer));
        dialog->accept();
        render();
        layers_list_->setCurrentRow(static_cast<int>(layers_.size()) - 1);
    });
    connect(choices, &QListWidget::itemDoubleClicked, dialog, [confirm] { confirm->click(); });
    refill({});
    dialog->open();
    search->setFocus();
}

void UnusualWhalesIndicatorChart::cancel() {
    if (!loading_)
        return;
    loading_ = false;
    requests_.clear();
    client_->cancel();
    render();
}

void UnusualWhalesIndicatorChart::load() {
    if (!live_ || !has_key_ || loading_)
        return;
    if (credential_generation_ != SecureStorage::instance().generation()) {
        const auto key = client_->has_api_key();
        set_source(true, key.is_ok() && key.value());
        if (!has_key_)
            return;
    }
    const auto price_query = technical_query({.id = QStringLiteral("SMA")});
    if (!uwindicators::validate(price_query).isEmpty())
        return;
    requests_ = {-1};
    price_ = {};
    for (int i = 0; i < layers_.size(); ++i) {
        auto& layer = layers_[i];
        layer.data = {};
        if (!layer.visible || !issue(layer).isEmpty())
            continue;
        requests_.append(i);
    }
    loading_ = true;
    render();
    request_next();
}

QUrl UnusualWhalesIndicatorChart::endpoint_for(int index) const {
    if (index < 0)
        return uwindicators::price_endpoint(technical_query({.id = QStringLiteral("SMA")}));
    const auto& layer = layers_.at(index);
    return layer.options ? uwstudies::endpoint(options_query(layer)) : uwindicators::endpoint(technical_query(layer));
}

void UnusualWhalesIndicatorChart::request_next() {
    if (credential_generation_ != SecureStorage::instance().generation()) {
        const auto key = client_->has_api_key();
        set_source(true, key.is_ok() && key.value());
        return;
    }
    if (requests_.isEmpty()) {
        loading_ = false;
        render();
        return;
    }
    client_->fetch_research(endpoint_for(requests_.front()));
}

void UnusualWhalesIndicatorChart::receive(const QJsonObject& payload, const QString& failure) {
    if (!loading_ || requests_.isEmpty())
        return;
    const int idx = requests_.takeFirst();
    if (idx == -1) {
        if (failure.isEmpty())
            price_ = uwindicators::parse_price(technical_query({.id = QStringLiteral("SMA")}), payload);
        else
            price_.error = failure;
    } else {
        const auto url = endpoint_for(idx);
        const auto apply = [&](int index) {
            auto& layer = layers_[index];
            if (!failure.isEmpty())
                layer.data.error = failure;
            else if (layer.options)
                layer.data = uwstudies::parse(options_query(layer), payload);
            else
                layer.data = as_study(uwindicators::parse(technical_query(layer), payload));
        };
        apply(idx);
        // Delta flow and vega flow use different fields of one response.
        requests_.removeIf([&](int pending) {
            if (endpoint_for(pending) != url)
                return false;
            apply(pending);
            return true;
        });
    }
    // A dataset can have its own entitlement. Continue on per-endpoint errors,
    // but stop on invalid credentials, throttling or transport failures.
    const int status = client_->last_http_status();
    const bool per_endpoint = status == 400 || status == 403 || status == 404 || status == 422;
    if (!failure.isEmpty() && !per_endpoint) {
        for (const int pending : std::as_const(requests_))
            layers_[pending].data.error = tr("Skipped after a provider error.");
        requests_.clear();
    }
    request_next();
}

void UnusualWhalesIndicatorChart::render() {
    const bool intraday = uwindicators::is_intraday(interval_->currentText());
    const auto price_query = technical_query({.id = QStringLiteral("SMA")});
    const auto symbol = price_query.ticker;
    const QString price_problem = uwindicators::validate(price_query);
    const auto format_time = [intraday](double ms, bool tick) {
        const auto dt = QDateTime::fromMSecsSinceEpoch(qRound64(ms), intraday ? eastern() : QTimeZone::utc());
        if (intraday)
            return dt.toString(tick ? QStringLiteral("HH:mm") : QStringLiteral("MMM d, yyyy HH:mm 'ET'"));
        return dt.toString(tick ? QStringLiteral("MMM d yy") : QStringLiteral("MMM d, yyyy"));
    };
    plot_->clear();
    plot_->set_time_formatter([format_time](double ms) { return format_time(ms, false); });
    plot_->set_tick_time_formatter([format_time](double ms) { return format_time(ms, true); });
    plot_->set_title(
        QStringLiteral("%1  ·  %2  ·  %3")
            .arg(symbol, interval_->currentText(), live_ ? QStringLiteral("Unusual Whales") : tr("Fictional sample")));
    plot_->set_export_name(QStringLiteral("%1-%2-%3-%4")
                               .arg(live_ ? QStringLiteral("UW") : QStringLiteral("Sample"), symbol,
                                    interval_->currentText(), session_->date().toString(Qt::ISODate)));
    // Reuse pane indices on every redraw. Independent studies never share a y-axis.
    int panes = 0;
    int valid_requests = 1;
    QStringList notes;
    double first_price = std::numeric_limits<double>::infinity();
    double last_price = -first_price;
    for (const auto& s : price_.series) {
        if (s.points.isEmpty())
            continue;
        plot_->add_series(
            {.name = tr("%1 close").arg(symbol), .points = s.points, .line_width = 2.2, .id = QStringLiteral("price")});
        for (const auto& point : s.points) {
            if (!std::isfinite(point.y()))
                continue;
            first_price = std::min(first_price, point.x());
            last_price = std::max(last_price, point.x());
        }
        break;
    }
    plot_->set_pane_title(0, std::isfinite(last_price) ? tr("Underlying close") : tr("Underlying close unavailable"));
    if (!price_.error.isEmpty())
        notes << tr("Price: %1").arg(price_.error);
    if (live_ && std::isfinite(last_price))
        notes << tr("Last price bar: %1.").arg(format_time(last_price, false));

    const QSignalBlocker list_block(layers_list_);
    const int selected = layers_list_->currentRow();
    for (int row = 0; row < layers_.size(); ++row) {
        const auto& layer = layers_.at(row);
        const QString name = layer_name(layer);
        const auto* o = layer.options ? study(layer.id) : nullptr;
        const auto* t = layer.options ? nullptr : technical(layer.id);
        if (!o && !t)
            continue;
        const bool overlay = o ? o->price_overlay : t->overlay;
        const QString unit = o ? o->unit : t->unit;
        const QString eligibility = issue(layer);
        QString problem = eligibility.isEmpty() ? layer.data.error : eligibility;
        const bool snapshot = !layer.data.levels.isEmpty();
        if (layer.visible && eligibility.isEmpty())
            ++valid_requests;
        if (snapshot && !(first_price < last_price))
            problem = tr("Two matching intraday price bars are needed for the snapshot levels.");
        const auto timestamp = layer.data.as_of.toTimeZone(eastern());
        const auto stamp = timestamp.toString(QStringLiteral("HH:mm 'ET'"));
        QString caption;
        if (!problem.isEmpty())
            caption = problem;
        else if (live_ && layer.data.series.isEmpty() && !snapshot)
            caption = tr("Awaiting load");
        else if (snapshot)
            caption = tr("Snapshot at %1").arg(stamp);
        else if (o)
            caption = o->scope;
        else
            caption = overlay ? tr("Price overlay") : unit;
        auto* item = layers_list_->item(row);
        if (!item)
            item = new QListWidgetItem(layers_list_);
        item->setText(name + '\n' + caption);
        item->setData(Qt::UserRole, layer.id);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(layer.visible ? Qt::Checked : Qt::Unchecked);
        item->setToolTip(QStringLiteral("%1\n%2\n%3").arg(name, o ? o->scope : t->label, caption));
        if (!layer.visible || !problem.isEmpty())
            continue;
        const QString series_prefix = layer.options ? layer.id : name;
        if (snapshot) {
            const QString basis = layer.id == "gex_oi" ? tr("OI") : tr("Vol");
            for (const auto& level : layer.data.levels) {
                const QString label = QStringLiteral("%1 %2").arg(basis, level.name);
                plot_->add_series({.name = label,
                                   .points = {{first_price, level.price}, {last_price, level.price}},
                                   .dashed = true,
                                   .id = series_prefix + '/' + level.name});
            }
            notes << tr("%1 dashed levels use the %2 snapshot across the selected session.").arg(basis, stamp);
        }
        if (layer.data.series.isEmpty())
            continue;
        int pane = 0;
        if (!overlay) {
            pane = ++panes;
            if (pane == plot_->pane_count())
                plot_->add_pane(0.52);
            plot_->set_pane_visible(pane, true);
            plot_->set_pane_title(pane, QStringLiteral("%1  ·  %2").arg(name, unit));
        }
        for (const auto& s : layer.data.series) {
            auto points = s.points;
            // Provider TA and OHLC endpoints can return different historical windows.
            // Limit comparisons to the underlying's actual coverage when it is known.
            if (t && first_price <= last_price)
                points.removeIf([&](const QPointF& p) { return p.x() < first_price || p.x() > last_price; });
            if (points.isEmpty()) {
                if (t)
                    notes << tr("%1 has no points in the price window.").arg(name);
                continue;
            }
            QString label = s.name;
            if (t)
                label = s.name == layer.id ? name : QStringLiteral("%1 · %2").arg(name, s.name);
            else if (o && panes > 1)
                label = QStringLiteral("%1 · %2").arg(name, s.name);
            plot_->add_series({.name = label, .points = points, .pane = pane, .id = series_prefix + '/' + s.name});
        }
    }
    if (layers_list_->count() > 0)
        layers_list_->setCurrentRow(std::clamp(selected, 0, layers_list_->count() - 1));
    remove_->setEnabled(layers_list_->currentRow() >= 0);
    for (int p = panes + 1; p < plot_->pane_count(); ++p)
        plot_->set_pane_visible(p, false);
    plot_->setMinimumHeight(230 + panes * 135);
    load_->setVisible(live_);
    load_->setEnabled(live_ && has_key_ && !loading_ && price_problem.isEmpty());
    load_->setToolTip(
        tr("Request the price and visible indicators from Unusual Whales. Up to %1 API requests.").arg(valid_requests));
    if (loading_) {
        plot_->set_state(Chart::State::Loading, tr("Loading from Unusual Whales…"));
    } else if (!plot_->series_ids().isEmpty()) {
        plot_->set_state(Chart::State::Ready);
    } else if (!price_problem.isEmpty()) {
        plot_->set_state(Chart::State::Empty, price_problem);
    } else if (!price_.error.isEmpty()) {
        plot_->set_state(Chart::State::Error, price_.error);
    } else if (live_) {
        plot_->set_state(Chart::State::Empty, has_key_ ? tr("Load chart to request the price and checked studies.")
                                                       : tr("Add your Unusual Whales API token to load this chart."));
    } else {
        plot_->set_state(Chart::State::Empty, tr("No fictional data for this selection."));
    }
    notes.removeDuplicates();
    notes.prepend(live_ ? tr("Provider data on demand. Coverage and delay depend on your API entitlements.")
                        : tr("Fictional sample. No API token required."));
    if (intraday)
        notes.append(tr("Intraday times are Eastern. Technical timestamps without a zone are interpreted as Eastern."));
    status_->setText(notes.join(' '));
}

} // namespace fincept::screens
