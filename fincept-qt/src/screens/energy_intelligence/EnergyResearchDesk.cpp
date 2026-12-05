#include "screens/energy_intelligence/EnergyResearchDesk.h"

#include "ui/charts/TimeSeriesChart.h"
#include "ui/widgets/FlowLayout.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDateEdit>
#include <QDateTimeEdit>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHeaderView>
#include <QHideEvent>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QRegularExpressionValidator>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTableWidget>
#include <QTimeEdit>
#include <QTimeZone>
#include <QVBoxLayout>

#include <cmath>

namespace fincept::screens {
namespace {
QString value_text(const QJsonValue& v) {
    if (v.isNull() || v.isUndefined())
        return QObject::tr("Unavailable");
    if (v.isArray())
        return QString::fromUtf8(QJsonDocument(v.toArray()).toJson(QJsonDocument::Compact));
    if (v.isObject())
        return QString::fromUtf8(QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact));
    if (v.isDouble())
        return QLocale().toString(v.toDouble(), 'g', 9);
    return v.toVariant().toString();
}
QString label(QString s) {
    s.replace('_', ' ');
    if (!s.isEmpty())
        s[0] = s[0].toUpper();
    return s;
}
} // namespace
EnergyResearchDesk::EnergyResearchDesk(QWidget* parent) : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* controls = new QWidget(this);
    auto* flow = new ui::FlowLayout(controls, 5, 3);
    flow->setContentsMargins(0, 0, 0, 0);
    flow->set_compact_hint(true);
    auto add = [&](QWidget* w, const QString& title) {
        w->setAccessibleName(title);
        w->setToolTip(title);
        flow->addWidget(w);
    };
    auto combo = [&](const QString& title, const QStringList& choices) {
        auto* w = new QComboBox(controls);
        w->addItems(choices);
        add(w, title);
        return w;
    };
    auto button = [&](const QString& title) {
        auto* w = new QPushButton(title, controls);
        add(w, title);
        return w;
    };
    series_ = combo(tr("Physical or financial observation series"), {});
    series_->addItem(tr("US commercial crude inventories"), "commercial_crude_stocks");
    series_->setObjectName("energySeries");
    series_->setMaximumWidth(290);
    freq_ = combo(tr("Calendar frequency"), {"native", "weekly", "monthly", "annual"});
    asset_ = combo(tr("Market benchmark or ticker"), {"WTI", "BRENT", "USO", "BNO", "XLE", "XOP", "FRO", "VLO", "XOM"});
    asset_->setEditable(true);
    asset_->setMaximumWidth(110);
    horizon_ = combo(tr("Forward holding period"), {});
    horizon_->setObjectName("energyHorizon");
    for (int days : {1, 3, 5, 10, 20})
        horizon_->addItem((days == 1 ? tr("Hold 1 session") : tr("Hold %1 sessions").arg(days)), days);
    horizon_->setCurrentIndex(2);
    transform_ = combo(tr("Physical series transformation"), {});
    transform_->addItem(tr("Period change"), "change");
    transform_->addItem(tr("Reported level"), "level");
    transform_->addItem(tr("Percent change"), "pct_change");
    tail_ = combo(tr("Which anomalies qualify for the study"), {});
    tail_->addItem(tr("Both tails"), "both");
    tail_->addItem(tr("High readings"), "high");
    tail_->addItem(tr("Low readings"), "low");
    direction_ = combo(tr("Direction tested for the underlying and long option position"), {});
    direction_->addItem(tr("Long asset / buy call"), 1);
    direction_->addItem(tr("Short asset / buy put"), -1);
    direction_->setObjectName("energyDirection");
    window_ = new QSpinBox(controls);
    window_->setRange(2, 5200);
    window_->setValue(52);
    window_->setPrefix(tr("Lookback "));
    add(window_, tr("Number of earlier observations for the rolling baseline"));
    min_history_ = new QSpinBox(controls);
    min_history_->setRange(2, 52);
    min_history_->setValue(20);
    min_history_->setPrefix(tr("Minimum "));
    add(min_history_, tr("Minimum earlier observations required for a score"));
    connect(window_, &QSpinBox::valueChanged, min_history_, &QSpinBox::setMaximum);
    metric_ = combo(tr("Alert metric"), {"level", "change", "z"});
    op_ = combo(tr("Alert comparison"), {"above", "below"});
    threshold_ = new QDoubleSpinBox(controls);
    threshold_->setDecimals(2);
    threshold_->setRange(.01, 100);
    threshold_->setValue(2);
    threshold_->setPrefix(tr("Threshold "));
    threshold_->setSuffix(tr(" σ"));
    add(threshold_, tr("Rolling anomaly threshold in standard deviations"));
    rule_threshold_ = new QDoubleSpinBox(controls);
    rule_threshold_->setDecimals(3);
    rule_threshold_->setRange(-1e10, 1e10);
    rule_threshold_->setValue(2);
    rule_threshold_->setPrefix(tr("Alert "));
    add(rule_threshold_, tr("Threshold in the metric's units"));
    cooldown_ = new QSpinBox(controls);
    cooldown_->setRange(0, 8760);
    cooldown_->setValue(24);
    cooldown_->setSuffix(tr(" h cooldown"));
    add(cooldown_, tr("Minimum hours between distinct alerts"));
    notify_ = new QCheckBox(tr("Show Velo notification"), controls);
    notify_->setChecked(true);
    add(notify_, tr("Show local toast when rule fires"));
    asof_on_ = new QCheckBox(tr("As of"), controls);
    add(asof_on_, tr("Use a historical information cutoff"));
    asof_ = new QDateTimeEdit(QDateTime::currentDateTimeUtc(), controls);
    asof_->setObjectName("energyAsOfUtc");
    asof_->setTimeZone(QTimeZone::UTC);
    asof_->setCalendarPopup(true);
    asof_->setDisplayFormat("yyyy-MM-dd HH:mm 'UTC'");
    asof_->setMaximumDateTime(QDateTime::currentDateTimeUtc());
    add(asof_, tr("Use only information available at this UTC date and time"));
    connect(asof_on_, &QCheckBox::toggled, asof_, &QWidget::setEnabled);
    asof_->setEnabled(false);
    tradable_ = new QCheckBox(tr("Model tradable bars"), controls);
    add(tradable_, tr("Model execution only when the imported price history supports it"));
    fees_ = new QDoubleSpinBox(controls);
    fees_->setRange(0, 500);
    fees_->setValue(1);
    fees_->setPrefix(tr("Fee "));
    fees_->setSuffix(" bp");
    add(fees_, tr("One-way transaction cost"));
    slippage_ = new QDoubleSpinBox(controls);
    slippage_->setRange(0, 500);
    slippage_->setValue(2);
    slippage_->setPrefix(tr("Slip "));
    slippage_->setSuffix(" bp");
    add(slippage_, tr("One-way slippage"));
    schedule_ = combo(tr("Check due free datasets while the workspace is visible"),
                      {tr("Automatic checks off"), tr("Check hourly"), tr("Check every 6 hours"), tr("Check daily")});
    retention_ = combo(tr("Alert history retention"), {});
    retention_->setObjectName("energyAlertRetention");
    retention_->addItem(tr("Alert history · keep all"), 0);
    retention_->addItem(tr("Alert history · 90 days"), 90);
    retention_->addItem(tr("Alert history · 365 days"), 365);
    retention_->setToolTip(tr("Saving removes older alert messages outside the chosen period. Original measurements "
                              "and release vintages are preserved."));
    save_schedule_ = button(tr("Save schedule"));
    weather_ = button(tr("Fetch Gulf weather notices"));
    primary_ = button(tr("View series"));
    primary_->setObjectName("energyRun");
    agency_ = button(tr("Import agency history…"));
    agency_->setObjectName("energyImportAgency");
    agency_->setToolTip(
        tr("Import an original EIA history file. Current-vintage values become available when imported."));
    connect(agency_, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getOpenFileName(this, tr("Import original agency history"), {},
                                                          tr("EIA history files (*.html *.htm *.txt *.zip)"));
        if (!path.isEmpty())
            emit requested(
                "agency_import",
                {{"series_id", series_->currentData().toString()}, {"path", path}, {"view_revision", view_revision_}});
    });
    fred_ = button(tr("FRED snapshot…"));
    fred_->setObjectName("energyFredSnapshot");
    connect(fred_, &QPushButton::clicked, this, &EnergyResearchDesk::open_fred);
    option_settings_ = button(tr("Option fills…"));
    connect(option_settings_, &QPushButton::clicked, this, &EnergyResearchDesk::option_settings);
    clear_quotes_ = button(tr("Clear quote file"));
    connect(clear_quotes_, &QPushButton::clicked, this, [this] {
        quote_file_.clear();
        clear_quotes_->hide();
        inputs_changed();
    });
    refresh_ = button(tr("Fetch provider history"));
    archive_ = button(tr("Fetch original release…"));
    load_file_ = button(tr("Import vintage CSV…"));
    remove_ = button(tr("Delete selected rule"));
    evaluate_ = button(tr("Evaluate rules"));
    connect(primary_, &QPushButton::clicked, this, [this] { run(section_ == "alerts" ? "rule_add" : section_); });
    connect(save_schedule_, &QPushButton::clicked, this, [this] { run("schedule"); });
    connect(weather_, &QPushButton::clicked, this, [this] { run("weather"); });
    connect(refresh_, &QPushButton::clicked, this, [this] { run("refresh"); });
    connect(archive_, &QPushButton::clicked, this, [this] {
        bool ok = false;
        const QString day = QInputDialog::getText(this, tr("Original weekly petroleum release"),
                                                  tr("EIA publication date (YYYY-MM-DD)"), QLineEdit::Normal, {}, &ok);
        if (ok && !day.isEmpty())
            emit requested("archive_release", {{"release_date", day}, {"series_id", "commercial_crude_stocks"}});
    });
    connect(evaluate_, &QPushButton::clicked, this, [this] { run("evaluate"); });
    connect(remove_, &QPushButton::clicked, this, [this] {
        if (group_->currentData().toString() != "rules" || table_->currentRow() < 0)
            return;
        const auto r = table_->item(table_->currentRow(), 0)->data(Qt::UserRole).toJsonObject();
        emit requested("rule_remove", {{"id", r["id"]}});
    });
    connect(load_file_, &QPushButton::clicked, this, [this] {
        const auto path = QFileDialog::getOpenFileName(this, load_file_->text(), {}, tr("CSV files (*.csv)"));
        if (path.isEmpty())
            return;
        if (section_ == "research") {
            quote_file_ = path;
            clear_quotes_->show();
            inputs_changed();
            run("research");
        } else
            emit requested("vintage_import", {{"path", path}, {"series_id", series_->currentData().toString()}});
    });
    layout->addWidget(controls);
    summary_ = new QLabel(this);
    summary_->setWordWrap(true);
    summary_->setTextFormat(Qt::PlainText);
    summary_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(summary_);
    chart_ = new ui::TimeSeriesChart(this);
    chart_->set_utc(true);
    chart_->setMinimumHeight(145);
    chart_->set_show_mode_buttons(false);
    layout->addWidget(chart_, 2);
    auto* bar = new QHBoxLayout;
    group_ = new QComboBox(this);
    group_->setAccessibleName(tr("Evidence table"));
    bar->addWidget(group_);
    bar->addStretch();
    detail_ = new QPushButton(tr("Inspect row"), this);
    bar->addWidget(detail_);
    layout->addLayout(bar);
    table_ = new QTableWidget(this);
    table_->setObjectName("energyTable");
    table_->setAlternatingRowColors(true);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setWordWrap(false);
    table_->verticalHeader()->hide();
    table_->horizontalHeader()->setSectionsMovable(true);
    table_->setMinimumWidth(100);
    layout->addWidget(table_, 3);
    connect(group_, &QComboBox::currentIndexChanged, this, &EnergyResearchDesk::display_group);
    connect(detail_, &QPushButton::clicked, this, [this] {
        if (table_->currentRow() < 0 || !table_->item(table_->currentRow(), 0))
            return;
        auto* d = new QDialog(this);
        d->setAttribute(Qt::WA_DeleteOnClose);
        d->setWindowTitle(tr("Energy research evidence"));
        auto* l = new QVBoxLayout(d);
        auto* t = new QPlainTextEdit(d);
        t->setReadOnly(true);
        auto obj = table_->item(table_->currentRow(), 0)->data(Qt::UserRole).toJsonObject();
        QStringList lines;
        for (auto i = obj.begin(); i != obj.end(); ++i)
            lines << label(i.key()) + "\n" + value_text(i.value());
        t->setPlainText(lines.join("\n\n"));
        l->addWidget(t);
        d->resize(560, 430);
        d->show();
    });
    connect(table_, &QTableWidget::cellDoubleClicked, this, [this](int row, int) {
        if (group_->currentData() == "universe" && table_->item(row, 0)) {
            auto key = table_->item(row, 0)->data(Qt::UserRole).toJsonObject()["series_id"].toString();
            const int index = series_->findData(key);
            if (index >= 0) {
                series_->setCurrentIndex(index);
                group_->setCurrentIndex(group_->findData("scanner"));
                run("signals");
                return;
            }
        }
        detail_->click();
    });
    table_->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    table_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    group_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    group_->setMinimumContentsLength(10);
    for (auto* field : {series_, freq_, horizon_, transform_, tail_, direction_})
        connect(field, &QComboBox::currentIndexChanged, this, &EnergyResearchDesk::inputs_changed);
    connect(asset_, &QComboBox::currentTextChanged, this, [this] {
        quote_file_.clear();
        clear_quotes_->hide();
        const QString name = asset_->currentText().trimmed().toUpper();
        const bool can_model = !name.isEmpty() && name != "WTI" && name != "BRENT";
        tradable_->setEnabled(can_model);
        if (!can_model)
            tradable_->setChecked(false);
        inputs_changed();
    });
    for (auto* field : {threshold_, slippage_, fees_})
        connect(field, &QDoubleSpinBox::valueChanged, this, &EnergyResearchDesk::inputs_changed);
    for (auto* field : {window_, min_history_})
        connect(field, &QSpinBox::valueChanged, this, &EnergyResearchDesk::inputs_changed);
    connect(asof_on_, &QCheckBox::toggled, this, [this](bool enabled) {
        if (enabled)
            asof_->setMaximumDateTime(QDateTime::currentDateTimeUtc());
        inputs_changed();
    });
    connect(asof_, &QDateTimeEdit::dateTimeChanged, this, &EnergyResearchDesk::inputs_changed);
    connect(tradable_, &QCheckBox::toggled, this, &EnergyResearchDesk::inputs_changed);
    connect(metric_, &QComboBox::currentTextChanged, this, [this] {
        rule_threshold_->setSuffix(
            metric_->currentText() == "z" ? tr(" σ") : " " + series_->currentData(Qt::UserRole + 1).toString());
    });
    connect(series_, &QComboBox::currentIndexChanged, this, [this] {
        if (section_ == "alerts")
            rule_threshold_->setSuffix(
                metric_->currentText() == "z" ? tr(" σ") : " " + series_->currentData(Qt::UserRole + 1).toString());
    });
    tradable_->setEnabled(false);
}

void EnergyResearchDesk::set_section(const QString& slug) {
    close_fred();
    ++view_revision_;
    configuring_ = true;
    section_ = slug;
    result_ = {};
    group_->clear();
    table_->clear();
    table_->setRowCount(0);
    configure();
    configuring_ = false;
    run(slug);
}
void EnergyResearchDesk::configure() {
    const bool home = section_ == "overview", fund = section_ == "fundamentals", rules = section_ == "alerts",
               res = section_ == "research", scan = section_ == "signals";
    auto show = [](bool visible, std::initializer_list<QWidget*> widgets) {
        for (auto* w : widgets)
            w->setVisible(visible);
    };
    show(!home, {series_});
    show(fund, {freq_, refresh_, archive_, agency_, fred_});
    show(fund || res, {load_file_});
    show(fund || res || scan, {asof_on_, asof_});
    show(res || scan, {asset_, horizon_, transform_, tail_, direction_, window_, min_history_, threshold_});
    show(res, {tradable_, fees_, slippage_, option_settings_});
    show(res && !quote_file_.isEmpty(), {clear_quotes_});
    show(rules, {rule_threshold_});
    rule_threshold_->setSuffix(metric_->currentText() == "z" ? tr(" σ")
                                                             : " " + series_->currentData(Qt::UserRole + 1).toString());
    show(rules, {metric_, op_, cooldown_, notify_, evaluate_, remove_});
    show(home, {schedule_, retention_, save_schedule_, weather_});
    chart_->setVisible(fund);
    primary_->setText(home    ? tr("Read local snapshots")
                      : fund  ? tr("View series")
                      : rules ? tr("Add alert rule")
                      : scan  ? tr("Scan exposures")
                              : tr("Run event study"));
    load_file_->setText(res ? tr("Load options quote CSV…") : tr("Import release vintage CSV…"));
    summary_->setText(tr("Reading local evidence…"));
}
void EnergyResearchDesk::run(const QString& action) {
    QJsonObject a{{"series_id", series_->currentData().toString()},
                  {"asset", asset_->currentText().trimmed().toUpper()},
                  {"frequency", freq_->currentText()},
                  {"threshold", section_ == "alerts" ? rule_threshold_->value() : threshold_->value()},
                  {"window", window_->value()},
                  {"view_revision", view_revision_},
                  {"min_history", min_history_->value()},
                  {"horizon", horizon_->currentData().toInt()},
                  {"direction", direction_->currentData().toInt()},
                  {"transform", transform_->currentData().toString()},
                  {"tail", tail_->currentData().toString()},
                  {"metric", metric_->currentText()},
                  {"op", op_->currentText()},
                  {"cooldown", cooldown_->value()},
                  {"notify", notify_->isChecked()},
                  {"tradable", tradable_->isChecked()},
                  {"fee_bps", fees_->value()},
                  {"slippage_bps", slippage_->value()}};
    if (asof_on_->isChecked() && (section_ == "fundamentals" || section_ == "signals" || section_ == "research"))
        a.insert("as_of", std::min(asof_->dateTime().toUTC(), QDateTime::currentDateTimeUtc()).toString(Qt::ISODate));
    if (action == "research")
        for (auto it = option_parameters_.begin(); it != option_parameters_.end(); ++it)
            a.insert(it.key(), it.value());
    if (action == "schedule") {
        constexpr int minutes[] = {0, 60, 360, 1440};
        a.insert("minutes", minutes[schedule_->currentIndex()]);
        a.insert("retention_days", retention_->currentData().toInt());
    }
    if (action == "research" && !quote_file_.isEmpty())
        a.insert("quote_file", quote_file_);
    emit requested(action, a);
}
void EnergyResearchDesk::accept(const QString& action, const QJsonObject& data) {
    if (action == "fred_snapshot") {
        show_fred(data);
        return;
    }
    if (data.contains("view_revision") && data["view_revision"].toInt() != view_revision_)
        return;
    if (data.contains("error")) {
        summary_->setText(data["error"].toString());
        return;
    }
    result_ = data;
    if (data.contains("catalog")) {
        const auto current = series_->currentData().toString();
        QSignalBlocker block(series_);
        series_->clear();
        for (const auto& v : data["catalog"].toArray()) {
            auto o = v.toObject();
            series_->addItem(o["name"].toString(), o["id"].toString());
            series_->setItemData(series_->count() - 1, o["unit"].toString(), Qt::UserRole + 1);
        }
        int idx = series_->findData(current);
        if (idx >= 0)
            series_->setCurrentIndex(idx);
    }
    if (section_ == "alerts")
        rule_threshold_->setSuffix(
            metric_->currentText() == "z" ? tr(" σ") : " " + series_->currentData(Qt::UserRole + 1).toString());
    const auto was = group_->currentData().toString();
    QSignalBlocker block(group_);
    group_->clear();
    auto tab = [&](QString title, QString key) { group_->addItem(title, key); };
    if (section_ == "overview") {
        tab(tr("Energy series and latest values"), "rows");
        tab(tr("Data source status & rights"), "sources");
        tab(tr("Request history"), "health");
        tab(tr("Gulf marine weather bulletins"), "weather");
        summary_->setText(tr("Historical observations · bundled receipt %1. Weather bulletin as of %2.")
                              .arg(data["receipt"].toString(), data["weather_asof"].toString(tr("unavailable"))));
        const int saved_retention = data["retention_days"].toVariant().toInt();
        retention_->setCurrentIndex(std::max(0, retention_->findData(saved_retention)));
        const auto interval = data["schedule"].toString();
        schedule_->setCurrentIndex(interval == "60" ? 1 : interval == "360" ? 2 : interval == "1440" ? 3 : 0);
    } else if (section_ == "fundamentals") {
        tab(tr("Historical observations"), "rows");
        tab(tr("Source and publication schedule"), "metadata");
        tab(tr("Last refresh"), "health");
        const auto m = data["metadata"].toObject();
        summary_->setText(tr("%1 · %2 periods · %3 stored versions. %4")
                              .arg(m["name"].toString())
                              .arg(data["total"].toInt())
                              .arg(data["vintages"].toInt())
                              .arg(data["note"].toString()));
        draw_history();
    } else if (section_ == "alerts") {
        tab(tr("Alert rules"), "rules");
        tab(tr("Triggered alerts and source evidence"), "alerts");
        summary_->setText(tr("Rules run on evaluation or after a foreground update. Cooldowns and duplicate checks "
                             "apply to each rule."));
    } else {
        if (section_ == "signals") {
            tab(tr("Physical series · double-click to investigate"), "universe");
            tab(tr("Related companies and forward returns"), "scanner");
        }
        tab(tr("Forward returns by horizon"), "events");
        tab(tr("Current observation"), "latest");
        tab(tr("Historical flags"), "anomalies");
        tab(tr("Lagged correlations"), "correlations");
        tab(tr("Walk-forward folds"), "walk_forward/folds");
        tab(tr("Underlying strategy"), "backtest");
        tab(tr("Options replay summary"), "options_backtest");
        tab(tr("Option executions"), "options_backtest/executions");
        tab(tr("Data quality"), "diagnostics");
        const auto latest = data["latest"].toObject();
        const auto diag = data["diagnostics"].toObject();
        QString score;
        if (latest["zscore"].isDouble()) {
            score = tr("Latest Z %1 (%2), period %3.")
                        .arg(QLocale().toString(latest["zscore"].toDouble(), 'f', 2),
                             latest["positive_anomaly"].toBool()   ? tr("high anomaly")
                             : latest["negative_anomaly"].toBool() ? tr("low anomaly")
                                                                   : tr("within threshold"),
                             latest["period"].toString());
        } else
            score = tr("The selected cutoff has insufficient history or variation for a Z-score.");
        const QString coverage = tr("%1 scored releases · %2 distinct entry sessions matched.")
                                     .arg(diag["scored_releases"].toInt())
                                     .arg(diag["matched_scored_sessions"].toInt());
        summary_->setText(
            tr("%1 · %2. %3 %4").arg(data["asset"].toString(), label(data["status"].toString()), score, coverage));
    }
    int index = group_->findData(was);
    group_->setCurrentIndex(std::max(index, 0));
    display_group();
}
void EnergyResearchDesk::draw_history() {
    chart_->clear();
    chart_->reset_x_range();
    QVector<QPointF> points;
    for (auto v : result_["rows"].toArray()) {
        auto r = v.toObject();
        auto date = QDate::fromString(r["period"].toString(), Qt::ISODate);
        if (date.isValid() && r["value"].isDouble())
            points.append({double(date.startOfDay(QTimeZone::UTC).toMSecsSinceEpoch()), r["value"].toDouble()});
    }
    auto m = result_["metadata"].toObject();
    chart_->set_title(m["name"].toString());
    if (points.isEmpty())
        chart_->set_state(ui::TimeSeriesChart::State::Empty, tr("No observations available at this cutoff"));
    else {
        chart_->add_series({.name = m["unit"].toString(), .points = points});
        chart_->set_state(ui::TimeSeriesChart::State::Ready);
    }
}
void EnergyResearchDesk::display_group() {
    const auto key = group_->currentData().toString();
    auto val = result_.value(key.section('/', 0, 0));
    if (key.contains('/')) {
        const auto parent = val.toObject();
        val = parent.value(key.section('/', 1, 1));
        if (val.toArray().isEmpty())
            val = QJsonObject{{"status", parent.value("status")}, {"reason", parent.value("reason")}};
    }
    auto rows = val.toArray();
    if (val.isObject() && !val.toObject().isEmpty()) {
        if (key == "latest" || key == "diagnostics" || key == "backtest" || key == "options_backtest" ||
            key == "metadata") {
            const auto obj = val.toObject();
            for (auto it = obj.begin(); it != obj.end(); ++it) {
                if (it.key() == "executions")
                    continue;
                rows.append(QJsonObject{{"measure", label(it.key())}, {"reading", it.value()}});
            }
        } else
            rows.append(val);
    }
    QStringList keys;
    const QStringList preferred = {"measure",         "reading",      "dataset",    "symbol",       "name",
                                   "series_id",       "period",       "horizon",    "lag_sessions", "n",
                                   "mean_return_pct", "hit_rate_pct", "adjusted_p", "pearson",      "mfe_pct",
                                   "mae_pct",         "value",        "unit",       "zscore",       "percentile",
                                   "status",          "reason",       "contract",   "test_from",    "test_through",
                                   "threshold",       "test_n",       "source",     "evidence"};
    QSet<QString> all;
    for (const auto& r : rows)
        for (const auto& k : r.toObject().keys())
            all.insert(k);
    for (const auto& k : preferred)
        if (all.remove(k))
            keys << k;
    auto rest = all.values();
    rest.sort();
    keys << rest;
    table_->setSortingEnabled(false);
    table_->clear();
    table_->setColumnCount(keys.size());
    QStringList names;
    for (const auto& k : keys)
        names << label(k);
    table_->setHorizontalHeaderLabels(names);
    const int count = std::min(1000, int(rows.size()));
    table_->setRowCount(count);
    for (int row = 0; row < count; ++row) {
        bool newest = key == "rows" && section_ == "fundamentals" || key == "anomalies";
        auto obj = rows.at(newest ? rows.size() - 1 - row : row).toObject();
        for (int c = 0; c < keys.size(); ++c) {
            auto* item = new QTableWidgetItem(value_text(obj.value(keys[c])));
            if (c == 0)
                item->setData(Qt::UserRole, obj);
            table_->setItem(row, c, item);
        }
    }
    for (int i = 0; i < keys.size(); ++i)
        table_->setColumnWidth(i, i == 0                 ? std::clamp(table_->width() / 3, 120, 195)
                                  : keys[i] == "reading" ? std::clamp(table_->width() * 2 / 3 - 24, 120, 760)
                                                         : 138);
    table_->setToolTip(tr("%1 rows. The grid displays up to 1,000. Inspect a row for full evidence.").arg(rows.size()));
    if (count)
        table_->selectRow(0);
    detail_->setEnabled(count > 0);
    remove_->setEnabled(key == "rules" && count > 0);
}

void EnergyResearchDesk::inputs_changed() {
    if (configuring_ || (section_ != "research" && section_ != "signals" && section_ != "fundamentals"))
        return;
    ++view_revision_;
    result_ = {};
    group_->clear();
    table_->clear();
    table_->setRowCount(0);
    detail_->setEnabled(false);
    if (section_ == "fundamentals") {
        chart_->clear();
        chart_->set_state(ui::TimeSeriesChart::State::Empty, tr("Choose View series to load the selected history."));
    }
    summary_->setText(section_ == "fundamentals" ? tr("Choose View series for the new selection.")
                      : section_ == "signals"    ? tr("Choose Scan exposures for the new settings.")
                                                 : tr("Choose Run event study for the new settings."));
}

void EnergyResearchDesk::hideEvent(QHideEvent* event) {
    close_fred();
    QWidget::hideEvent(event);
}

void EnergyResearchDesk::close_fred() {
    if (fred_dialog_)
        fred_dialog_->reject();
    fred_dialog_.clear();
    fred_series_.clear();
    fred_vintage_.clear();
}

void EnergyResearchDesk::open_fred() {
    if (section_ != "fundamentals")
        return;
    if (fred_dialog_) {
        fred_dialog_->raise();
        return;
    }
    auto* dialog = new QDialog(this);
    fred_dialog_ = dialog;
    dialog->setObjectName("energyFredViewer");
    dialog->setWindowTitle(tr("FRED economic series"));
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    auto* layout = new QVBoxLayout(dialog);
    auto* terms = new QLabel(dialog);
    terms->setWordWrap(true);
    terms->setOpenExternalLinks(true);
    terms->setText(
        tr("This product uses the FRED® API but is not endorsed or certified by the Federal Reserve Bank of St. Louis."
           "<br><br>By using Velo’s FRED feature, you agree to be bound by the "
           "<a href=\"https://fred.stlouisfed.org/legal/\">FRED® API Terms of Use</a>. "
           "Use your <a href=\"https://fredaccount.stlouisfed.org/apikeys\">own FRED API key</a>. "
           "This viewer clears the key after the request and discards the displayed observations when you leave."));
    layout->addWidget(terms);
    auto* form = new QFormLayout;
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    layout->addLayout(form);
    auto* series = new QComboBox(dialog);
    series->setObjectName("energyFredSeries");
    series->setMinimumContentsLength(10);
    series->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    for (const auto& item : QList<QPair<QString, QString>>{{"IPG211S", tr("Oil and gas extraction")},
                                                           {"INDPRO", tr("Industrial production")},
                                                           {"CPIAUCSL", tr("Consumer price index")},
                                                           {"UNRATE", tr("Unemployment rate")},
                                                           {"DGS10", tr("10-year Treasury yield")},
                                                           {"FEDFUNDS", tr("Effective federal funds rate")},
                                                           {"DTWEXBGS", tr("Nominal broad US dollar index")}})
        series->addItem(item.second + " · " + item.first, item.first);
    form->addRow(tr("Series"), series);
    auto* use_vintage = new QCheckBox(tr("Historical vintage"), dialog);
    use_vintage->setObjectName("energyFredUseVintage");
    auto* vintage = new QDateEdit(QDateTime::currentDateTimeUtc().date(), dialog);
    vintage->setObjectName("energyFredVintage");
    vintage->setCalendarPopup(true);
    vintage->setMaximumDate(QDateTime::currentDateTimeUtc().date());
    vintage->setDisplayFormat("yyyy-MM-dd");
    vintage->setEnabled(false);
    form->addRow(use_vintage, vintage);
    connect(use_vintage, &QCheckBox::toggled, vintage, &QWidget::setEnabled);
    auto* secret = new QLineEdit(dialog);
    secret->setObjectName("energyFredKey");
    secret->setEchoMode(QLineEdit::Password);
    secret->setMaxLength(32);
    secret->setContextMenuPolicy(Qt::NoContextMenu);
    secret->setClearButtonEnabled(true);
    secret->setValidator(new QRegularExpressionValidator(QRegularExpression("[a-z0-9]{32}"), secret));
    form->addRow(tr("FRED API key"), secret);
    auto* status = new QLabel(dialog);
    status->setObjectName("energyFredStatus");
    status->setWordWrap(true);
    status->setTextFormat(Qt::PlainText);
    layout->addWidget(status);
    auto* rows = new QTableWidget(0, 2, dialog);
    rows->setObjectName("energyFredRows");
    rows->setHorizontalHeaderLabels({tr("Period"), tr("Value")});
    rows->setEditTriggers(QAbstractItemView::NoEditTriggers);
    rows->setSelectionMode(QAbstractItemView::NoSelection);
    rows->setContextMenuPolicy(Qt::NoContextMenu);
    rows->setDragEnabled(false);
    rows->verticalHeader()->hide();
    rows->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    rows->setVisible(false);
    layout->addWidget(rows, 1);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    layout->addWidget(buttons);
    auto* fetch = buttons->addButton(tr("Fetch snapshot"), QDialogButtonBox::ActionRole);
    fetch->setObjectName("energyFetchFred");
    fetch->setEnabled(false);
    connect(secret, &QLineEdit::textChanged, dialog,
            [secret, fetch] { fetch->setEnabled(secret->hasAcceptableInput()); });
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    connect(fetch, &QPushButton::clicked, dialog, [this, secret, series, use_vintage, vintage, status, fetch, rows] {
        if (!secret->hasAcceptableInput())
            return;
        fred_series_ = series->currentData().toString();
        fred_vintage_ = use_vintage->isChecked() ? vintage->date().toString(Qt::ISODate) : QString{};
        const QJsonObject request{{"series_id", fred_series_},
                                  {"key", secret->text()},
                                  {"vintage_date", fred_vintage_},
                                  {"view_revision", ++fred_revision_}};
        secret->clear();
        secret->setEnabled(false);
        series->setEnabled(false);
        use_vintage->setEnabled(false);
        vintage->setEnabled(false);
        fetch->setEnabled(false);
        rows->clearContents();
        rows->setRowCount(0);
        rows->hide();
        status->setText(tr("Requesting this series from FRED…"));
        emit requested("fred_snapshot", request);
    });
    connect(dialog, &QDialog::finished, this, [this, dialog, secret, rows] {
        secret->clear();
        rows->clearContents();
        rows->setRowCount(0);
        if (fred_dialog_ == dialog) {
            fred_dialog_.clear();
            fred_series_.clear();
            fred_vintage_.clear();
        }
    });
    dialog->resize(std::clamp(width() - 24, 285, 540), std::clamp(height() - 24, 260, 580));
    dialog->open();
}

void EnergyResearchDesk::show_fred(const QJsonObject& data) {
    if (section_ != "fundamentals" || !isVisible() || !fred_dialog_ || !fred_dialog_->isVisible() ||
        fred_series_.isEmpty() || (data.contains("view_revision") && data["view_revision"].toInt() != fred_revision_))
        return;
    auto* rows = fred_dialog_->findChild<QTableWidget*>("energyFredRows");
    auto* status = fred_dialog_->findChild<QLabel*>("energyFredStatus");
    if (!rows || !status)
        return;
    rows->clearContents();
    rows->setRowCount(0);
    rows->hide();
    // Only the dedicated transient viewer handles these observations. Do not pass
    // its response to the normal table, plot, evidence inspector or export path.
    const auto meta = data["metadata"].toObject();
    if (data.contains("error") || meta["series_id"].toString() != fred_series_ ||
        data["as_of"].toString() != fred_vintage_ || !data["rows"].isArray()) {
        status->setText(tr("This snapshot is unavailable. Close the viewer to try again."));
        return;
    }
    const auto values = data["rows"].toArray();
    rows->setRowCount(values.size());
    const QString unit = meta["unit"].toString();
    rows->setHorizontalHeaderLabels({tr("Period"), unit.isEmpty() ? tr("Value") : unit});
    for (int i = 0; i < values.size(); ++i) {
        auto value = values.at(i).toObject();
        rows->setItem(i, 0, new QTableWidgetItem(value["period"].toString()));
        rows->setItem(i, 1, new QTableWidgetItem(value_text(value["value"])));
    }
    rows->setVisible(!values.isEmpty());
    status->setText(tr("%1 · %2 observations · %3")
                        .arg(meta["name"].toString(fred_series_))
                        .arg(values.size())
                        .arg(fred_vintage_.isEmpty() ? tr("current vintage") : tr("vintage %1").arg(fred_vintage_)));
}

void EnergyResearchDesk::option_settings() {
    QDialog dialog(this);
    dialog.setObjectName("energyOptionFillSettings");
    dialog.setWindowTitle(tr("Option fill assumptions"));
    auto* layout = new QVBoxLayout(&dialog);
    auto* form = new QFormLayout;
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    layout->addLayout(form);
    auto spin = [&](const QString& key, const QString& name, int minimum, int maximum, int def) {
        auto* field = new QSpinBox(&dialog);
        field->setRange(minimum, maximum);
        field->setValue(option_parameters_.value(key).toInt(def));
        form->addRow(name, field);
        return field;
    };
    auto real = [&](const QString& key, const QString& name, double maximum, double def) {
        auto* field = new QDoubleSpinBox(&dialog);
        field->setDecimals(2);
        field->setRange(0, maximum);
        field->setValue(option_parameters_.value(key).toDouble(def));
        form->addRow(name, field);
        return field;
    };
    auto clock = [&](const QString& key, const QString& name, const QString& def) {
        auto* field = new QTimeEdit(QTime::fromString(option_parameters_.value(key).toString(def), "HH:mm"), &dialog);
        field->setDisplayFormat("HH:mm");
        form->addRow(name, field);
        return field;
    };
    auto* min = spin("option_min_dte", tr("Minimum days to expiry"), 1, 730, 7);
    auto* aim = spin("option_target_dte", tr("Target days to expiry"), 1, 730, 30);
    auto* max = spin("option_max_dte", tr("Maximum days to expiry"), 1, 730, 60);
    auto* age = spin("option_max_quote_age_minutes", tr("Maximum quote age (minutes)"), 0, 60, 5);
    auto* volume = spin("option_min_volume", tr("Minimum contract volume"), 0, 100000000, 0);
    auto* interest = spin("option_min_open_interest", tr("Minimum open interest"), 0, 100000000, 0);
    auto* spread = real("option_max_spread_pct", tr("Maximum spread (% of midpoint)"), 200, 15);
    auto* fee = real("option_commission_per_contract", tr("Commission ($ per contract per side)"), 1000, .65);
    auto* slip = real("option_slippage_per_share", tr("Extra slippage ($ per share per side)"), 1000, 0);
    auto* entry = clock("option_entry_time_utc", tr("Entry time (UTC)"), "15:00");
    auto* exit = clock("option_exit_time_utc", tr("Exit time (UTC)"), "20:00");
    auto* issue = new QLabel(&dialog);
    issue->setWordWrap(true);
    layout->addWidget(issue);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        if (min->value() > aim->value() || aim->value() > max->value() || entry->time() >= exit->time()) {
            issue->setText(tr("Choose a target within the expiry range and an exit time after the entry time."));
            return;
        }
        option_parameters_ = {{"option_min_dte", min->value()},
                              {"option_target_dte", aim->value()},
                              {"option_max_dte", max->value()},
                              {"option_max_quote_age_minutes", age->value()},
                              {"option_min_volume", volume->value()},
                              {"option_min_open_interest", interest->value()},
                              {"option_max_spread_pct", spread->value()},
                              {"option_commission_per_contract", fee->value()},
                              {"option_slippage_per_share", slip->value()},
                              {"option_entry_time_utc", entry->time().toString("HH:mm")},
                              {"option_exit_time_utc", exit->time().toString("HH:mm")}};
        dialog.accept();
        inputs_changed();
    });
    dialog.exec();
}
} // namespace fincept::screens
