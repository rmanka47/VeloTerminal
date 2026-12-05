#include "screens/energy_intelligence/EnergyMaritime.h"

#include "ui/theme/Theme.h"
#include "ui/widgets/FlowLayout.h"
#include "ui/widgets/WorldMapWidget.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDateEdit>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QHeaderView>
#include <QHideEvent>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMap>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QResizeEvent>
#include <QSet>
#include <QSignalBlocker>
#include <QSlider>
#include <QSplitter>
#include <QStackedWidget>
#include <QTabWidget>
#include <QTableWidget>
#include <QTimeZone>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <limits>

namespace fincept::screens {
namespace {

// Limits apply to presentation only. The archive worker owns its persisted data and ingestion limits.
constexpr int marineMaxVessels = 2000;
constexpr int marineMaxFixes = 240;
constexpr int marineRows = 250;
constexpr int marineMaxLegs = 12000;
constexpr int marineMaxFrames = 360;
constexpr qint64 marineDelay = 72LL * 3600;
const QString marineMissing = QStringLiteral("—");

QString marine_text(const QJsonObject& obj, const QString& key) {
    const auto value = obj.value(key);
    if (value.isDouble())
        return QString::number(value.toDouble(), 'g', 15);
    return value.toString().trimmed();
}

QString marine_value(const QJsonObject& obj, const QString& key) {
    const QString value = marine_text(obj, key);
    return value.isEmpty() ? marineMissing : value;
}

double marine_number(const QJsonObject& obj, const QString& key) {
    const auto value = obj.value(key);
    bool ok = value.isDouble();
    const double result = ok ? value.toDouble() : value.toString().toDouble(&ok);
    return ok && std::isfinite(result) ? result : std::numeric_limits<double>::quiet_NaN();
}

QString marine_format(double value, int decimals = 1) {
    return std::isfinite(value) ? QLocale().toString(value, 'f', decimals) : marineMissing;
}

qint64 marine_stamp(const QJsonValue& value) {
    const auto dt = QDateTime::fromString(value.toString(), Qt::ISODate);
    // The worker uses UTC. A source without an offset cannot establish an archive timestamp here.
    return dt.isValid() && dt.timeSpec() != Qt::LocalTime ? dt.toSecsSinceEpoch() : 0;
}

QString marine_utc(qint64 time) {
    return time > 0
               ? QDateTime::fromSecsSinceEpoch(time, QTimeZone::UTC).toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"))
               : marineMissing;
}

QString marine_utc(const QJsonValue& value) {
    return marine_utc(marine_stamp(value));
}

QString marine_direction(double degrees) {
    if (!std::isfinite(degrees) || degrees < 0 || degrees >= 360)
        return marineMissing;
    static const QStringList compass{"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
    return QStringLiteral("%1° %2").arg(QString::number(qRound(degrees)), compass[qRound(degrees / 45.) % 8]);
}

QLabel* marine_label(QWidget* parent, const char* name) {
    auto* label = new QLabel(parent);
    label->setObjectName(QString::fromLatin1(name));
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return label;
}

QTableWidget* marine_table(QWidget* parent, const char* name, const QStringList& columns) {
    auto* table = new QTableWidget(0, static_cast<int>(columns.size()), parent);
    table->setObjectName(QString::fromLatin1(name));
    table->setHorizontalHeaderLabels(columns);
    table->verticalHeader()->hide();
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setAlternatingRowColors(true);
    table->setWordWrap(false);
    table->setShowGrid(false);
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    table->horizontalHeader()->setStretchLastSection(true);
    table->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    for (int c = 0; c < columns.size() - 1; ++c)
        table->setColumnWidth(c, std::max(88, table->fontMetrics().horizontalAdvance(columns.at(c)) + 22));
    return table;
}

void marine_row(QTableWidget* table, int row, const QStringList& cells, int source_index = -1) {
    for (int col = 0; col < cells.size(); ++col) {
        auto* cell = table->item(row, col);
        if (!cell) {
            cell = new QTableWidgetItem();
            table->setItem(row, col, cell);
        }
        cell->setText(cells[col]);
        cell->setToolTip(cells[col]);
        if (!col)
            cell->setData(Qt::UserRole, source_index);
    }
}

QString marine_region(const QJsonObject& obj) {
    auto id = marine_text(obj, "region_id");
    return id.isEmpty() ? marine_text(obj, "region") : id;
}

} // namespace

EnergyMaritime::EnergyMaritime(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("energyMaritime"));
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(6);
    auto* sources = new QHBoxLayout;
    toolbar_rows_.append(sources);
    auto* action_box = new QWidget(this);
    auto* source_actions = new ui::FlowLayout(action_box, 5, 3);
    source_ = marine_label(this, "energyMaritimeSource");
    source_->setText(tr("Historical civilian tanker AIS"));
    sources->addWidget(source_, 1);
    open_ = new QPushButton(tr("Regional archives…"), this);
    open_->setObjectName(QStringLiteral("energyOpenRegionalArchive"));
    open_->setToolTip(tr("Open regional tanker observations or port calls."));
    import_ = new QPushButton(tr("Import AIS archive…"), this);
    import_->setObjectName(QStringLiteral("energyImportMaritimeArchive"));
    import_->setToolTip(tr("Import a historical AIS file in supported NOAA CSV format from this computer."));
    source_actions->addWidget(open_);
    source_actions->addWidget(import_);
    sources->addWidget(action_box);
    root->addLayout(sources);
    coverage_ = marine_label(this, "energyMaritimeCoverage");
    root->addWidget(coverage_);
    auto* filters = new QHBoxLayout;
    toolbar_rows_.append(filters);
    auto* region_box = new QWidget(this);
    auto* region_fields = new QHBoxLayout(region_box);
    region_fields->setContentsMargins(0, 0, 0, 0);
    search_ = new QLineEdit(this);
    search_->setObjectName(QStringLiteral("energyMaritimeSearch"));
    search_->setClearButtonEnabled(true);
    filters->addWidget(search_, 1);
    auto* zone = new QLabel(tr("Region"), this);
    region_ = new QComboBox(this);
    region_->setObjectName(QStringLiteral("energyMaritimeRegion"));
    region_->addItem(tr("All archive regions"), QString());
    zone->setBuddy(region_);
    region_fields->addWidget(zone);
    region_fields->addWidget(region_, 1);
    filters->addWidget(region_box);
    root->addLayout(filters);
    pages_ = new QStackedWidget(this);
    pages_->addWidget(build_tracker());
    pages_->addWidget(build_ports());
    pages_->addWidget(build_shipping());
    root->addWidget(pages_, 1);
    timer_ = new QTimer(this);
    timer_->setInterval(550);
    connect(open_, &QPushButton::clicked, this, &EnergyMaritime::choose_archive);
    connect(import_, &QPushButton::clicked, this, [this] {
        const auto path =
            QFileDialog::getOpenFileName(this, tr("Import historical tanker AIS"), {},
                                         tr("NOAA AIS archives (*.csv *.CSV *.csv.gz *.gz *.zip);;All files (*)"));
        if (!path.isEmpty())
            request(QStringLiteral("maritime_import"), {{"path", path}});
    });
    connect(search_, &QLineEdit::textChanged, this, [this] { render_section(false); });
    connect(region_, &QComboBox::currentIndexChanged, this, [this] { render_section(true); });
    connect(play_, &QPushButton::clicked, this, [this] {
        if (timer_->isActive()) {
            stop_playback();
            return;
        }
        if (time_->value() == time_->maximum())
            time_->setValue(0);
        timer_->start();
        play_->setText(tr("Pause"));
    });
    connect(timer_, &QTimer::timeout, this, [this] {
        if (time_->value() < time_->maximum())
            time_->setValue(time_->value() + 1);
        if (time_->value() >= time_->maximum())
            stop_playback();
    });
    connect(time_, &QSlider::valueChanged, this, [this] { draw_fleet(false); });
    connect(map_mode_, &QComboBox::currentIndexChanged, this, [this] { draw_fleet(false); });
    connect(ports_layer_, &QCheckBox::toggled, this,
            [this](bool on) { map_->set_reference_layer(ui::MapLayer::Ports, on); });
    connect(map_, &ui::WorldMapWidget::pin_clicked, this, [this](int id) {
        if (map_mode_->currentIndex() == 0) {
            select_vessel(id);
            return;
        }
        if (id < 0 || id >= density_members_.size())
            return;
        QStringList names;
        for (const int i : density_members_.at(id).mid(0, 6))
            names << vessels_.at(i).name;
        vessel_info_->setText(tr("%1 vessels in this degree cell at the playback time. %2")
                                  .arg(density_members_.at(id).size())
                                  .arg(names.join(QStringLiteral(" · "))));
    });
    connect(fleet_, &QTableWidget::currentCellChanged, this, [this](int row, int, int, int) {
        const auto* item = fleet_->item(row, 0);
        if (item)
            select_vessel(item->data(Qt::UserRole).toInt());
    });
    connect(ports_, &QTableWidget::itemSelectionChanged, this, &EnergyMaritime::show_calls);
    connect(routes_, &QTableWidget::itemSelectionChanged, this, &EnergyMaritime::show_legs);
    arrange_toolbars(width());
}

QWidget* EnergyMaritime::build_tracker() {
    auto* page = new QWidget(this);
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* tools = new QHBoxLayout;
    toolbar_rows_.append(tools);
    auto* tool_box = new QWidget(page);
    auto* map_tools = new ui::FlowLayout(tool_box, 5, 3);
    map_mode_ = new QComboBox(page);
    map_mode_->setObjectName(QStringLiteral("energyTankerMapMode"));
    map_mode_->addItems({tr("Vessel positions"), tr("Vessel density · 1° cells")});
    map_tools->addWidget(map_mode_);
    ports_layer_ = new QCheckBox(tr("Port locations"), page);
    ports_layer_->setToolTip(tr("Show the bundled Natural Earth port reference layer."));
    map_tools->addWidget(ports_layer_);
    auto* fit = new QPushButton(tr("Fit map"), page);
    connect(fit, &QPushButton::clicked, this, [this] { map_->fit_to_pins(); });
    map_tools->addWidget(fit);
    tools->addWidget(tool_box);
    fleet_info_ = marine_label(page, "energyFleetCount");
    tools->addWidget(fleet_info_, 1);
    layout->addLayout(tools);
    auto* split = new QSplitter(Qt::Vertical, page);
    split->setChildrenCollapsible(false);
    map_ = new ui::WorldMapWidget(split);
    map_->setObjectName(QStringLiteral("energyTankerMap"));
    map_->set_minimum_fit_padding(0.12);
    map_->setAccessibleName(tr("Historical civilian tanker positions on the offline world map"));
    fleet_ = marine_table(
        split, "energyTankerTable",
        {tr("Vessel"), tr("MMSI"), tr("Last report (UTC)"), tr("Speed (kn)"), tr("Course"), tr("Destination")});
    fleet_->setColumnWidth(0, 190);
    fleet_->setColumnWidth(2, 178);
    split->setStretchFactor(0, 3);
    split->setStretchFactor(1, 1);
    split->setSizes({350, 125});
    layout->addWidget(split, 1);
    auto* playback = new QHBoxLayout;
    play_ = new QPushButton(tr("Play"), page);
    play_->setObjectName(QStringLiteral("energyTankerPlayback"));
    playback->addWidget(play_);
    time_ = new QSlider(Qt::Horizontal, page);
    time_->setObjectName(QStringLiteral("energyTankerTime"));
    time_->setAccessibleName(tr("Historical observation time"));
    playback->addWidget(time_, 1);
    time_label_ = marine_label(page, "energyTankerClock");
    time_label_->setWordWrap(false);
    playback->addWidget(time_label_);
    layout->addLayout(playback);
    vessel_info_ = marine_label(page, "energyTankerDetail");
    layout->addWidget(vessel_info_);
    return page;
}

QWidget* EnergyMaritime::build_ports() {
    auto* page = new QWidget(this);
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    port_info_ = marine_label(page, "energyPortSummary");
    auto* top = new QHBoxLayout;
    toolbar_rows_.append(top);
    top->addWidget(port_info_, 1);
    reference_ports_ = new QCheckBox(tr("Include ports without observations"), page);
    reference_ports_->setObjectName(QStringLiteral("energyShowReferencePorts"));
    top->addWidget(reference_ports_);
    connect(reference_ports_, &QCheckBox::toggled, this, &EnergyMaritime::draw_ports);
    layout->addLayout(top);
    auto* split = new QSplitter(Qt::Vertical, page);
    ports_ =
        marine_table(split, "energyPortTable",
                     {tr("Port"), tr("Region"), tr("Arrivals"), tr("Departures"), tr("Slow-approach vessels"),
                      tr("Vessels observed"), tr("Occupancy"), tr("Median dwell (h)"), tr("Mean completed visit (h)"),
                      tr("Completed visits"), tr("Slow episodes"), tr("Mean slow episode (h)")});
    ports_->setColumnWidth(0, 210);
    ports_->horizontalHeaderItem(4)->setToolTip(
        tr("Observed slow approaches are a congestion proxy. A qualifying episode contains at least 30 minutes at or "
           "below 0.7 knots in the port approach ring."));
    ports_->horizontalHeaderItem(8)->setToolTip(
        tr("Arithmetic mean duration of observed port visits with both entry and exit."));
    calls_ = marine_table(split, "energyPortCalls",
                          {tr("Event (UTC)"), tr("Vessel"), tr("Event"), tr("Confidence"), tr("Tanker type"),
                           tr("Arrived with cargo"), tr("Evidence strength / 100"), tr("Evidence")});
    calls_->setColumnWidth(0, 178);
    calls_->setColumnWidth(1, 154);
    calls_->setColumnWidth(3, 168);
    split->setSizes({220, 160});
    layout->addWidget(split, 1);
    auto* detail = new QPlainTextEdit(page);
    detail->setObjectName(QStringLiteral("energyPortEventDetail"));
    detail->setAccessibleName(tr("Selected port event evidence"));
    detail->setReadOnly(true);
    detail->setMaximumHeight(94);
    detail->hide();
    layout->addWidget(detail);
    connect(calls_, &QTableWidget::itemSelectionChanged, detail, [this, detail] {
        const auto selected = calls_->selectedItems();
        const auto* event = selected.isEmpty() ? nullptr : calls_->item(selected.front()->row(), 0);
        const auto text = event ? event->toolTip() : QString();
        detail->setPlainText(text);
        detail->setVisible(!text.isEmpty());
    });
    return page;
}

QWidget* EnergyMaritime::build_shipping() {
    auto* page = new QWidget(this);
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    route_info_ = marine_label(page, "energyShippingSummary");
    auto* top = new QHBoxLayout;
    toolbar_rows_.append(top);
    top->addWidget(route_info_, 1);
    import_cargo_ = new QPushButton(tr("Import cargo evidence…"), page);
    import_cargo_->setObjectName(QStringLiteral("energyImportCargoEvidence"));
    import_cargo_->setToolTip(tr("Import a local CSV of historical, documented shipments and quantities."));
    top->addWidget(import_cargo_);
    connect(import_cargo_, &QPushButton::clicked, this, [this] {
        const auto path = QFileDialog::getOpenFileName(this, tr("Import historical cargo evidence"), {},
                                                       tr("Cargo evidence (*.csv *.CSV)"));
        if (!path.isEmpty())
            request(QStringLiteral("maritime_cargo_import"), {{"path", path}});
    });
    layout->addLayout(top);
    auto* tabs = shipping_tabs_ = new QTabWidget(page);
    tabs->setObjectName(QStringLiteral("energyShippingTabs"));
    activity_ = marine_table(tabs, "energyShippingDaily",
                             {tr("Day (UTC)"), tr("Port"), tr("Observed vessels"), tr("AIS reports"), tr("Arrivals"),
                              tr("Departures"), tr("Evidence")});
    activity_->setColumnWidth(1, 170);
    tabs->addTab(activity_, tr("Port traffic by day"));
    auto* split = new QSplitter(Qt::Vertical, tabs);
    routes_ = marine_table(split, "energyShippingRoutes",
                           {tr("Observed origin"), tr("Observed destination"), tr("Matched legs"), tr("Vessels"),
                            tr("Median transit (h)")});
    routes_->setColumnWidth(0, 195);
    routes_->setColumnWidth(1, 195);
    legs_ = marine_table(split, "energyShippingLegs",
                         {tr("Vessel"), tr("Departure (UTC)"), tr("Arrival (UTC)"), tr("Confidence"), tr("Cargo"),
                          tr("Quantity"), tr("Arrived with cargo"), tr("Evidence")});
    legs_->setColumnWidth(1, 176);
    legs_->setColumnWidth(2, 176);
    split->setSizes({220, 160});
    tabs->addTab(split, tr("Completed voyages"));
    history_ =
        marine_table(tabs, "energyRegionHistory",
                     {tr("Region"), tr("UTC day"), tr("Reports"), tr("Vessels"), tr("Coverage (h)"), tr("Matched days"),
                      tr("Baseline vessels"), tr("Difference"), tr("Change (%)"), tr("Method")});
    history_->setColumnWidth(0, 175);
    tabs->addTab(history_, tr("Regional history"));
    auto* cargo_page = new QWidget(tabs);
    auto* cargo_layout = new QVBoxLayout(cargo_page);
    cargo_layout->setContentsMargins(0, 4, 0, 0);
    auto* saved = new QPushButton(tr("Open saved cargo evidence"), cargo_page);
    saved->setObjectName(QStringLiteral("energyOpenSavedCargo"));
    cargo_layout->addWidget(saved, 0, Qt::AlignLeft);
    connect(saved, &QPushButton::clicked, this, [this] { request(QStringLiteral("maritime_cargo")); });
    cargo_ = marine_table(cargo_page, "energyCargoTable",
                          {tr("Commodity"), tr("Origin"), tr("Destination"), tr("Quantity"), tr("Range"), tr("Unit"),
                           tr("Evidence status")});
    cargo_layout->addWidget(cargo_, 1);
    cargo_detail_ = new QPlainTextEdit(cargo_page);
    cargo_detail_->setObjectName(QStringLiteral("energyCargoDetails"));
    cargo_detail_->setAccessibleName(tr("Selected shipment evidence and sources"));
    cargo_detail_->setReadOnly(true);
    cargo_detail_->setMaximumHeight(135);
    cargo_layout->addWidget(cargo_detail_);
    tabs->addTab(cargo_page, tr("Cargo evidence"));
    connect(cargo_, &QTableWidget::itemSelectionChanged, this, &EnergyMaritime::show_cargo);
    layout->addWidget(tabs, 1);
    return page;
}

void EnergyMaritime::set_section(const QString& slug) {
    const int page =
        QStringList{QStringLiteral("tankers"), QStringLiteral("ports"), QStringLiteral("shipping")}.indexOf(slug);
    if (page < 0)
        return;
    stop_playback();
    if (section_ != slug) {
        const QSignalBlocker block(search_);
        search_->clear();
    }
    section_ = slug;
    pages_->setCurrentIndex(page);
    search_->setPlaceholderText(page == 0   ? tr("Search vessel, MMSI or destination")
                                : page == 1 ? tr("Search port or region")
                                            : tr("Search route, port or vessel"));
    render_section(false);
    if (!loaded_ && pending_.isEmpty())
        request(QStringLiteral("maritime"));
}

void EnergyMaritime::choose_archive() {
    auto* dialog = new QDialog(this);
    dialog->setObjectName(QStringLiteral("energyArchivePicker"));
    dialog->setWindowTitle(tr("Regional tanker archives"));
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    auto* form = new QFormLayout(dialog);
    auto* sources = new QComboBox(dialog);
    sources->setObjectName(QStringLiteral("energyRegionalSource"));
    sources->addItems({tr("U.S. Gulf · NOAA tanker tracks"), tr("Sköldvik · Fintraffic tanker calls"),
                       tr("Finnish port · request a historical day")});
    form->addRow(tr("Source"), sources);
    auto* port = new QComboBox(dialog);
    for (const auto& name :
         QStringList{"Sköldvik (FISKV)", "Turku (FITKU)", "Helsinki (FIHEL)", "Kotka (FIKTK)", "Naantali (FINLI)"})
        port->addItem(name, name.section('(', -1).left(5));
    form->addRow(tr("Port"), port);
    auto* date = new QDateEdit(dialog);
    date->setCalendarPopup(true);
    date->setDisplayFormat(QStringLiteral("yyyy-MM-dd"));
    date->setMaximumDate(QDateTime::currentDateTimeUtc().date().addDays(-1));
    date->setDate(date->maximumDate());
    form->addRow(tr("UTC day"), date);
    auto* info = marine_label(dialog, "energyArchiveDescription");
    form->addRow(info);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, dialog);
    auto* confirm = buttons->addButton(tr("Open archive"), QDialogButtonBox::AcceptRole);
    confirm->setObjectName(QStringLiteral("energyLoadSelectedArchive"));
    form->addRow(buttons);
    const auto update = [=] {
        const int index = sources->currentIndex();
        form->setRowVisible(port, index == 2);
        form->setRowVisible(date, index == 2);
        if (index == 0)
            info->setText(tr("January 1, 2023 · Texas coast · bundled historical AIS observations."));
        else if (index == 1)
            info->setText(
                tr("May 1, 2025 · Finland · bundled port-call records with reported arrival and departure times."));
        else
            info->setText(tr("Request one completed UTC day of tanker calls from the free Fintraffic Digitraffic "
                             "public service. Recent days return port-level totals."));
        confirm->setText(index == 2 ? tr("Request historical calls") : tr("Open archive"));
    };
    connect(sources, &QComboBox::currentIndexChanged, dialog, update);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    connect(confirm, &QPushButton::clicked, dialog, [=, this] {
        const int index = sources->currentIndex();
        dialog->accept();
        if (index == 2)
            request(QStringLiteral("maritime_fintraffic"),
                    {{"port", port->currentData().toString()}, {"date", date->date().toString(Qt::ISODate)}});
        else
            request(QStringLiteral("maritime_archive"),
                    index == 0 ? QJsonObject{} : QJsonObject{{"source", "fintraffic"}});
    });
    update();
    dialog->open();
}

void EnergyMaritime::request(const QString& action, const QJsonObject& args) {
    if (!pending_.isEmpty())
        return;
    stop_playback();
    pending_ = action;
    open_->setEnabled(false);
    import_->setEnabled(false);
    import_cargo_->setEnabled(false);
    coverage_->setText(tr("Reading archive…"));
    emit requested(action, args);
}

void EnergyMaritime::accept(const QString& action, const QJsonObject& result) {
    if (pending_ != action || action.isEmpty())
        return;
    pending_.clear();
    open_->setEnabled(true);
    import_->setEnabled(true);
    import_cargo_->setEnabled(true);
    if (!result.value("error").toString().isEmpty()) {
        render_section(false);
        coverage_->setText(tr("Archive request failed. %1").arg(result.value("error").toString()));
        return;
    }
    loaded_ = true;
    apply_snapshot(result);
    if (action == QStringLiteral("maritime_cargo_import") || action == QStringLiteral("maritime_cargo"))
        shipping_tabs_->setCurrentIndex(3);
}

void EnergyMaritime::apply_snapshot(const QJsonObject& snapshot) {
    snapshot_ = snapshot;
    const auto coverage = snapshot_.value("coverage").toObject();
    QStringList provenance;
    for (const auto& field : {"provider", "region", "license"})
        if (const auto value = marine_text(coverage, field); !value.isEmpty())
            provenance << value;
    source_->setText(provenance.isEmpty() ? tr("Historical civilian tanker AIS")
                                          : provenance.join(QStringLiteral("  ·  ")));
    const auto first = marine_stamp(coverage.value("first"));
    const auto last = marine_stamp(coverage.value("last"));
    QStringList summary;
    if (first && last)
        summary << tr("Observed %1 to %2 UTC.").arg(marine_utc(first), marine_utc(last));
    if (coverage.value("rows_scanned").isDouble() && coverage.value("rows_retained").isDouble())
        summary << tr("Source rows scanned: %2. Retained observations: %1.")
                       .arg(marine_value(coverage, "rows_retained"), marine_value(coverage, "rows_scanned"));
    if (coverage.value("truncated").toBool())
        summary << tr("Archive coverage is partial.");
    if (const auto status = marine_text(coverage, "status"); !status.isEmpty())
        summary << status;
    if (const auto note = marine_text(coverage, "notes"); !note.isEmpty())
        summary << note;
    if (summary.isEmpty())
        summary << tr("Open a regional archive or import historical NOAA AIS observations.");
    coverage_->setText(summary.join(' '));
    QStringList metadata;
    if (const auto asof = marine_stamp(coverage.value("as_of")); asof > 0)
        metadata << tr("Source as of %1 UTC").arg(marine_utc(asof));
    if (const auto release = marine_stamp(coverage.value("available_at")); release > 0)
        metadata << tr("Available %1 UTC").arg(marine_utc(release));
    for (const auto& field : {"attribution", "source_url", "license_url"})
        if (const auto value = marine_text(coverage, field); !value.isEmpty())
            metadata << value;
    coverage_->setToolTip(metadata.join('\n'));
    source_->setToolTip(coverage_->toolTip());
    ports_by_id_.clear();
    for (const auto& item : snapshot.value("ports").toArray()) {
        const auto port = item.toObject();
        ports_by_id_.insert(marine_text(port, "id"), port);
    }
    vessels_.clear();
    frames_.clear();
    selected_.clear();
    shown_ports_.clear();
    QSet<qint64> times;
    const auto cutoff = QDateTime::currentSecsSinceEpoch() - marineDelay;
    const auto rows = snapshot.value("vessels").toArray();
    for (const auto& entry : rows) {
        if (vessels_.size() >= marineMaxVessels)
            break;
        const auto record = entry.toObject();
        Vessel vessel{marine_text(record, "mmsi"), marine_value(record, "name"), marine_region(record), {}, record, {}};
        if (vessel.id.isEmpty())
            continue;
        vessel.search = (vessel.name + ' ' + vessel.id + ' ' + marine_text(record, "imo") + ' ' +
                         marine_text(record, "destination"))
                            .toCaseFolded();
        const auto add_fix = [cutoff, &vessel](const QJsonObject& data, const char* time_key, int segment) {
            const auto time = marine_stamp(data.value(time_key));
            const auto lat = marine_number(data, "lat"), lon = marine_number(data, "lon");
            if (!time || time > cutoff || !std::isfinite(lat) || !std::isfinite(lon) || std::abs(lat) > 90 ||
                std::abs(lon) > 180)
                return;
            vessel.fixes.append({time, segment, lat, lon, marine_number(data, "sog_kn"), marine_number(data, "cog_deg"),
                                 marine_number(data, "heading_deg")});
        };
        auto segments = record.value("segments").toArray();
        if (segments.isEmpty())
            segments.append(record.value("positions"));
        const int first_segment = std::max(0, static_cast<int>(segments.size()) - 8);
        const int allowance = (marineMaxFixes - 1) / std::max<qsizetype>(1, segments.size() - first_segment);
        // Keep segment discontinuities. Gaps cannot establish a voyage.
        add_fix(record, "timestamp", int(segments.size()) - 1);
        for (int segment = first_segment; segment < segments.size(); ++segment) {
            const auto points = segments.at(segment).toArray();
            const int count = int(std::min<qsizetype>(points.size(), allowance));
            for (int n = 0; n < count; ++n) {
                const auto i = n * (points.size() - 1) / std::max(1, count - 1);
                add_fix(points.at(i).toObject(), "time", segment);
            }
        }
        std::stable_sort(vessel.fixes.begin(), vessel.fixes.end(),
                         [](const auto& a, const auto& b) { return a.time < b.time; });
        vessel.fixes.erase(std::unique(vessel.fixes.begin(), vessel.fixes.end(),
                                       [](const auto& a, const auto& b) { return a.time == b.time; }),
                           vessel.fixes.end());
        if (vessel.fixes.isEmpty())
            continue;
        for (const auto& fix : std::as_const(vessel.fixes))
            times.insert(fix.time);
        vessels_.append(std::move(vessel));
    }
    const auto all = [&] {
        auto sorted = times.values();
        std::sort(sorted.begin(), sorted.end());
        return sorted;
    }();
    const int count = static_cast<int>(std::min<qsizetype>(all.size(), marineMaxFrames));
    for (int n = 0; n < count; ++n)
        frames_.append(all.at(n * (all.size() - 1) / std::max(1, count - 1)));
    {
        const QSignalBlocker block(time_);
        time_->setRange(0, std::max(0, static_cast<int>(frames_.size()) - 1));
        time_->setValue(time_->maximum());
    }
    const QString previous = region_->currentData().toString();
    {
        const QSignalBlocker block(region_);
        region_->clear();
        region_->addItem(tr("All archive regions"), QString());
        const auto regions = snapshot.value("regions").toArray();
        for (const auto& entry : regions) {
            const auto r = entry.toObject();
            const auto id = marine_text(r, "id");
            if (!id.isEmpty())
                region_->addItem(marine_value(r, "name"), id);
            const int item = region_->findData(id);
            if (item > 0) {
                region_->setItemData(item, r.value("bounds").toArray().toVariantList(), Qt::UserRole + 1);
                region_->setItemData(item, marine_text(r, "coverage"), Qt::ToolTipRole);
            }
        }
        region_->setCurrentIndex(std::max(0, region_->findData(previous)));
    }
    render_section(true);
}

void EnergyMaritime::stop_playback() {
    timer_->stop();
    play_->setText(tr("Play"));
}

void EnergyMaritime::arrange_toolbars(int width) {
    const bool narrow = width < std::max(660, fontMetrics().horizontalAdvance(QLatin1Char('M')) * 72);
    for (auto* row : std::as_const(toolbar_rows_))
        row->setDirection(narrow ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
}

void EnergyMaritime::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    arrange_toolbars(event->size().width());
}

void EnergyMaritime::hideEvent(QHideEvent* event) {
    stop_playback();
    QWidget::hideEvent(event);
}

bool EnergyMaritime::matches_region(const QString& id) const {
    const auto selected = region_->currentData().toString();
    return selected.isEmpty() || selected == id;
}

bool EnergyMaritime::matches_location(double lat, double lon) const {
    const auto bounds = region_->currentData(Qt::UserRole + 1).toList();
    return bounds.size() == 4 && lon >= bounds[0].toDouble() && lon <= bounds[2].toDouble() &&
           lat >= bounds[1].toDouble() && lat <= bounds[3].toDouble();
}

bool EnergyMaritime::matches_port(const QJsonObject& port) const {
    return matches_region(marine_region(port)) ||
           matches_location(marine_number(port, "lat"), marine_number(port, "lon"));
}

bool EnergyMaritime::matches_shipment(const QJsonObject& leg) const {
    return matches_region(marine_region(leg)) || matches_port(ports_by_id_.value(marine_text(leg, "origin_id"))) ||
           matches_port(ports_by_id_.value(marine_text(leg, "destination_id")));
}

const EnergyMaritime::Fix* EnergyMaritime::fix_at(const Vessel& vessel) const {
    if (frames_.isEmpty())
        return nullptr;
    const auto when = frames_.at(time_->value());
    const auto it = std::upper_bound(vessel.fixes.cbegin(), vessel.fixes.cend(), when,
                                     [](qint64 t, const Fix& fix) { return t < fix.time; });
    return it == vessel.fixes.cbegin() ? nullptr : &*std::prev(it);
}

void EnergyMaritime::render_section(bool reframe) {
    if (section_ == "tankers")
        draw_fleet(reframe);
    else if (section_ == "ports")
        draw_ports();
    else if (section_ == "shipping")
        draw_shipping();
}

void EnergyMaritime::draw_fleet(bool reframe) {
    const QString term = search_->text().trimmed().toCaseFolded();
    const bool density = map_mode_->currentIndex() == 1;
    QMap<QPair<int, int>, QVector<int>> cells;
    QVector<ui::MapPin> pins;
    shown_vessels_.clear();
    density_members_.clear();
    int selected = -1;
    for (int i = 0; i < vessels_.size(); ++i) {
        const auto& v = vessels_.at(i);
        const auto* fix = fix_at(v);
        if (!fix || !v.search.contains(term))
            continue;
        if (region_->currentIndex() > 0 && !matches_location(fix->lat, fix->lon))
            continue;
        if (v.id == selected_)
            selected = i;
        shown_vessels_.append(i);
        if (density) {
            cells[{int(std::floor(fix->lat)), int(std::floor(fix->lon))}].append(i);
        } else {
            const QString label =
                QStringLiteral("%1 · %2\n%3 UTC · %4 kn · %5")
                    .arg(v.name, v.id, marine_utc(fix->time), marine_format(fix->speed), marine_direction(fix->course));
            pins.append({fix->lat, fix->lon, label, QColor(ui::colors::CYAN), 4.5, i});
        }
    }
    if (density) {
        for (auto it = cells.cbegin(); it != cells.cend(); ++it) {
            const auto& members = it.value();
            const QString label = tr("%1 unique vessels in this 1° cell").arg(members.size());
            const double radius = std::min(18., 4. + std::sqrt(double(members.size())) * 2);
            pins.append({it.key().first + .5, it.key().second + .5, label, QColor(ui::colors::AMBER), radius,
                         int(density_members_.size())});
            density_members_.append(members);
        }
    }
    map_->set_cluster_threshold(density ? std::numeric_limits<int>::max() : 9);
    map_->set_pins(pins);
    map_->set_overlay_message(pins.isEmpty() ? tr("No archived tanker fixes for this selection") : QString());
    if (reframe && !pins.isEmpty())
        map_->fit_to_pins();
    const int count = static_cast<int>(std::min<qsizetype>(shown_vessels_.size(), marineRows));
    {
        const QSignalBlocker block(fleet_);
        fleet_->setUpdatesEnabled(false);
        fleet_->setRowCount(count);
        for (int i = 0; i < count; ++i) {
            const int index = shown_vessels_.at(i);
            const auto& v = vessels_.at(index);
            const auto& f = *fix_at(v);
            const QString destination =
                f.time == v.fixes.last().time ? marine_value(v.info, "destination") : marineMissing;
            marine_row(
                fleet_, i,
                {v.name, v.id, marine_utc(f.time), marine_format(f.speed), marine_direction(f.course), destination},
                index);
        }
        if (selected < 0) {
            fleet_->clearSelection();
            fleet_->setCurrentCell(-1, -1);
        }
        fleet_->setUpdatesEnabled(true);
    }
    play_->setEnabled(frames_.size() > 1);
    time_->setEnabled(frames_.size() > 1);
    time_label_->setText(frames_.isEmpty() ? tr("No observation time")
                                           : marine_utc(frames_.at(time_->value())) + QStringLiteral(" UTC"));
    const auto total = snapshot_.value("coverage").toObject().value("total_vessels");
    fleet_info_->setText(tr("%1 last-known vessel positions · %2 listed").arg(shown_vessels_.size()).arg(count) +
                         (total.isDouble() ? tr(" · %1 vessels in archive").arg(total.toInt()) : QString()));
    if (selected >= 0)
        select_vessel(selected);
    else {
        selected_.clear();
        vessel_info_->setText(
            tr("Select a vessel to inspect its reported position and track through the playback time."));
    }
}

void EnergyMaritime::select_vessel(int index) {
    if (index < 0 || index >= vessels_.size() || !shown_vessels_.contains(index))
        return;
    const auto& v = vessels_.at(index);
    const auto* f = fix_at(v);
    if (!f)
        return;
    selected_ = v.id;
    QVector<QPointF> track;
    for (const auto& p : v.fixes) {
        if (p.time > f->time)
            break;
        if (p.segment == f->segment)
            track.append({p.lat, p.lon});
    }
    map_->set_track_path(track);
    if (map_mode_->currentIndex() == 0)
        map_->set_selected_pin(index, false);
    const int row = shown_vessels_.indexOf(index);
    if (row < fleet_->rowCount() && fleet_->currentRow() != row)
        fleet_->selectRow(row);
    const QString type =
        marine_text(v.info, "subtype").isEmpty() ? marine_value(v.info, "type") : marine_text(v.info, "subtype");
    QStringList details;
    if (!marine_text(v.info, "imo").isEmpty())
        details << tr("IMO %1").arg(marine_text(v.info, "imo"));
    for (const auto& pair :
         {qMakePair(QStringLiteral("length_m"), tr("length %1 m")),
          qMakePair(QStringLiteral("width_m"), tr("beam %1 m")), qMakePair(QStringLiteral("dwt"), tr("%1 DWT"))}) {
        if (std::isfinite(marine_number(v.info, pair.first)))
            details << pair.second.arg(marine_format(marine_number(v.info, pair.first), 0));
    }
    if (const auto cls = marine_text(v.info, "size_class"); !cls.isEmpty())
        details << cls;
    if (f->time == v.fixes.last().time) {
        if (const auto dest = marine_text(v.info, "destination"); !dest.isEmpty())
            details << tr("declared destination %1").arg(dest);
        if (const auto eta = marine_stamp(v.info.value("eta")); eta > 0)
            details << tr("declared ETA %1 UTC").arg(marine_utc(eta));
        if (std::isfinite(marine_number(v.info, "draught_m")))
            details << tr("reported draught %1 m").arg(marine_format(marine_number(v.info, "draught_m")));
    }
    vessel_info_->setText(
        tr("%1 · MMSI %2 · %3 · %4 UTC · %5°, %6° · %7 kn · course %8 · heading %9 · %10 archived fixes")
            .arg(v.name, v.id, type, marine_utc(f->time), marine_format(f->lat, 3), marine_format(f->lon, 3),
                 marine_format(f->speed), marine_direction(f->course), marine_direction(f->heading))
            .arg(track.size()) +
        (details.isEmpty() ? QString() : QStringLiteral("\n") + details.join(QStringLiteral(" · "))));
}

void EnergyMaritime::draw_ports() {
    const auto term = search_->text().trimmed();
    const QString prev = ports_->currentRow() >= 0 && ports_->currentRow() < shown_ports_.size()
                             ? marine_text(shown_ports_.at(ports_->currentRow()), "id")
                             : QString();
    shown_ports_.clear();
    int selected = 0;
    int matching = 0;
    const auto ports = snapshot_.value("ports").toArray();
    for (const auto& item : ports) {
        const auto port = item.toObject();
        if (!reference_ports_->isChecked() && port.value("arrivals").isNull() && port.value("departures").isNull() &&
            !port.value("observed_vessels").toInt())
            continue;
        if (!matches_port(port) ||
            !(marine_text(port, "name") + ' ' + marine_text(port, "region") + ' ' + marine_region(port))
                 .contains(term, Qt::CaseInsensitive))
            continue;
        ++matching;
        if (shown_ports_.size() >= marineRows)
            continue;
        shown_ports_.append(port);
    }
    std::stable_sort(shown_ports_.begin(), shown_ports_.end(), [](const auto& a, const auto& b) {
        const auto a_calls = a.value("calls").toArray().size(), b_calls = b.value("calls").toArray().size();
        if (a_calls != b_calls)
            return a_calls > b_calls;
        return a.value("observed_vessels").toInt() > b.value("observed_vessels").toInt();
    });
    for (int i = 0; i < shown_ports_.size(); ++i)
        if (!prev.isEmpty() && marine_text(shown_ports_[i], "id") == prev)
            selected = i;
    const QSignalBlocker block(ports_);
    ports_->setRowCount(static_cast<int>(shown_ports_.size()));
    for (int i = 0; i < shown_ports_.size(); ++i) {
        const auto& port = shown_ports_.at(i);
        const int region_row = region_->findData(marine_region(port));
        const QString region = region_row > 0 ? region_->itemText(region_row) : marine_region(port);
        marine_row(
            ports_, i,
            {marine_value(port, "name"), region, marine_value(port, "arrivals"), marine_value(port, "departures"),
             marine_value(port, port.contains("waiting_observed_vessels") ? "waiting_observed_vessels" : "waiting"),
             (port.value("arrivals").isNull() && port.value("departures").isNull())
                 ? marineMissing
                 : marine_value(port, "observed_vessels"),
             marine_value(port, "occupancy"), marine_format(marine_number(port, "median_dwell_hours")),
             marine_number(port, "completed_visit_count") > 0
                 ? marine_format(marine_number(port, "mean_dwell_hours"), 2)
                 : marineMissing,
             marine_value(port, "completed_visit_count"), marine_value(port, "observed_wait_episodes"),
             marine_number(port, "observed_wait_episodes") > 0
                 ? marine_format(marine_number(port, "mean_wait_hours"), 2)
                 : marineMissing});
        ports_->item(i, 0)->setToolTip(marine_value(port, "basis"));
    }
    ports_->setMaximumHeight(
        shown_ports_.size() <= 5
            ? int(ports_->horizontalHeader()->height() +
                  std::max<qsizetype>(1, shown_ports_.size()) * ports_->verticalHeader()->defaultSectionSize() + 20)
            : QWIDGETSIZE_MAX);
    if (!shown_ports_.isEmpty())
        ports_->selectRow(selected);
    show_calls();
    if (matching > marineRows)
        port_info_->setText(tr("Showing %1 of %2 ports. ").arg(marineRows).arg(matching) + port_info_->text());
}

void EnergyMaritime::show_calls() {
    const int row = ports_->currentRow();
    calls_->setRowCount(0);
    if (row < 0 || row >= shown_ports_.size()) {
        port_info_->setText(tr("No ports match the current archive and filters."));
        return;
    }
    const auto& port = shown_ports_.at(row);
    auto calls = port.value("calls").toArray();
    if (calls.isEmpty()) {
        const auto all = snapshot_.value("events").toArray();
        for (const auto& entry : all) {
            const auto record = entry.toObject();
            if (marine_text(record, "port_id") == marine_text(port, "id") && !marine_text(port, "id").isEmpty())
                calls.append(record);
        }
    }
    const auto cutoff = QDateTime::currentSecsSinceEpoch() - marineDelay;
    QVector<QJsonObject> eligible;
    for (const auto& item : calls) {
        const auto event = item.toObject();
        const auto t = marine_stamp(event.value("time"));
        if (t > 0 && t <= cutoff)
            eligible.append(event);
    }
    std::sort(eligible.begin(), eligible.end(), [](const auto& a, const auto& b) {
        return marine_stamp(a.value("time")) > marine_stamp(b.value("time"));
    });
    const int count = static_cast<int>(std::min<qsizetype>(eligible.size(), marineRows));
    calls_->setRowCount(count);
    for (int i = 0; i < count; ++i) {
        const auto& e = eligible.at(i);
        const double strength = marine_number(e, "evidence_score");
        const bool scored = marine_text(e, "confidence").startsWith(QStringLiteral("Inferred"), Qt::CaseInsensitive) &&
                            std::isfinite(strength) && strength >= 0 && strength <= 100;
        marine_row(calls_, i,
                   {marine_utc(e.value("time")), marine_value(e, "name"), marine_value(e, "event"),
                    marine_value(e, "confidence"), marine_value(e, "subtype"),
                    e.value("arrival_with_cargo").isBool()
                        ? (e.value("arrival_with_cargo").toBool() ? tr("Reported yes") : tr("Reported no"))
                        : marineMissing,
                    scored ? marine_format(strength, 0) : marineMissing, marine_value(e, "evidence")});
        QStringList evidence{QStringLiteral("%1 · %2 · %3 UTC")
                                 .arg(marine_value(e, "name"), marine_value(e, "event"), marine_utc(e.value("time")))};
        const auto source = marine_text(snapshot_.value("coverage").toObject(), "provider");
        if (!source.isEmpty())
            evidence << source;
        if (const auto basis = marine_text(e, "evidence"); !basis.isEmpty())
            evidence << basis;
        if (scored) {
            evidence << tr("Heuristic evidence strength %1/100").arg(marine_format(strength, 0));
            if (const auto basis = marine_text(e, "evidence_basis"); !basis.isEmpty())
                evidence << basis;
            for (const auto& pair : {qMakePair(QStringLiteral("bracket_minutes"), tr("Crossing bracket %1 min")),
                                     qMakePair(QStringLiteral("low_speed_fixes"), tr("%1 low-speed fixes")),
                                     qMakePair(QStringLiteral("low_speed_minutes"), tr("Low speed for %1 min"))}) {
                if (std::isfinite(marine_number(e, pair.first)))
                    evidence << pair.second.arg(marine_value(e, pair.first));
            }
        }
        for (const auto& pair : {qMakePair(QStringLiteral("earliest"), tr("Earliest bound")),
                                 qMakePair(QStringLiteral("latest"), tr("Latest bound")),
                                 qMakePair(QStringLiteral("reported_at"), tr("Source report")),
                                 qMakePair(QStringLiteral("evidence_known_at"), tr("Evidence available"))})
            if (const auto stamp = marine_stamp(e.value(pair.first)); stamp > 0)
                evidence << pair.second + ' ' + marine_utc(stamp) + QStringLiteral(" UTC");
        if (const auto url = marine_text(e, "source_url"); !url.isEmpty())
            evidence << url;
        calls_->item(i, 0)->setToolTip(evidence.join('\n'));
        calls_->item(i, calls_->columnCount() - 1)->setToolTip(evidence.join('\n'));
    }
    if (count > 0)
        calls_->selectRow(0);
    QStringList facts{marine_value(port, "name"), tr("%1 dated events").arg(eligible.size())};
    if (std::isfinite(marine_number(port, "waiting_observed_vessels")) &&
        std::isfinite(marine_number(port, "observed_wait_episodes")))
        facts << tr("Slow-approach proxy · %1 vessels in %2 episodes")
                     .arg(marine_value(port, "waiting_observed_vessels"), marine_value(port, "observed_wait_episodes"));
    if (marine_number(port, "completed_visit_count") > 0 && std::isfinite(marine_number(port, "mean_dwell_hours")))
        facts << tr("Mean completed visit %1 h (%2 visits)")
                     .arg(marine_format(marine_number(port, "mean_dwell_hours"), 2),
                          marine_value(port, "completed_visit_count"));
    if (std::isfinite(marine_number(port, "median_wait_hours")))
        facts << tr("Median wait %1 h").arg(marine_format(marine_number(port, "median_wait_hours")));
    if (const auto basis = marine_text(port, "basis"); !basis.isEmpty())
        facts << basis;
    if (const auto status = marine_text(port, "status"); !status.isEmpty())
        facts << status;
    port_info_->setText(facts.join(QStringLiteral("  ·  ")));
}

void EnergyMaritime::draw_history() {
    struct Row {
        QString region;
        QJsonObject data;
    };
    QVector<Row> days;
    const auto term = search_->text().trimmed();
    for (const auto& entry : snapshot_.value("regions").toArray()) {
        const auto region = entry.toObject();
        if (!matches_region(marine_text(region, "id")))
            continue;
        const auto name = marine_value(region, "name");
        for (const auto& observation : region.value("history").toArray()) {
            const auto record = observation.toObject();
            if ((name + ' ' + marine_text(record, "date")).contains(term, Qt::CaseInsensitive))
                days.append({name, record});
        }
    }
    std::sort(days.begin(), days.end(), [](const Row& a, const Row& b) {
        const auto ad = a.data.value("date").toString(), bd = b.data.value("date").toString();
        return ad != bd ? ad > bd : a.region < b.region;
    });
    const int count = int(std::min<qsizetype>(days.size(), marineRows));
    history_->setRowCount(count);
    for (int i = 0; i < count; ++i) {
        const auto& [name, d] = days.at(i);
        marine_row(history_, i,
                   {name, marine_value(d, "date"), marine_value(d, "observations"), marine_value(d, "observed_vessels"),
                    marine_format(marine_number(d, "coverage_hours"), 2), marine_value(d, "matched_days"),
                    marine_format(marine_number(d, "baseline_vessels")),
                    marine_format(marine_number(d, "deviation_vessels")),
                    marine_format(marine_number(d, "deviation_pct")), marine_value(d, "method")});
    }
}

void EnergyMaritime::draw_cargo() {
    const QString term = search_->text().trimmed();
    const auto cutoff = QDateTime::currentSecsSinceEpoch() - marineDelay;
    shown_cargo_.clear();
    for (const auto& item : snapshot_.value("shipping").toArray()) {
        const auto row = item.toObject();
        const auto departure = marine_stamp(row.value("departure")), arrival = marine_stamp(row.value("arrival"));
        const auto custody = marine_stamp(row.value("event_time"));
        if ((!departure && !arrival && !custody) || custody > cutoff || departure > cutoff || arrival > cutoff ||
            !matches_shipment(row))
            continue;
        if (marine_text(row, "commodity").isEmpty() && marine_text(row, "cargo").isEmpty() &&
            !std::isfinite(marine_number(row, "quantity")))
            continue;
        if (marine_text(row, "source_document").isEmpty() && marine_text(row, "source_url").isEmpty())
            continue;
        const QString searchable = marine_text(row, "cargo") + ' ' + marine_text(row, "commodity") + ' ' +
                                   marine_text(row, "origin") + ' ' + marine_text(row, "destination") + ' ' +
                                   marine_text(row, "source_document") + ' ' + marine_text(row, "name");
        if (!searchable.contains(term, Qt::CaseInsensitive))
            continue;
        shown_cargo_.append(row);
    }
    std::sort(shown_cargo_.begin(), shown_cargo_.end(), [](const auto& a, const auto& b) {
        return marine_stamp(a.value("reported_at")) > marine_stamp(b.value("reported_at"));
    });
    const int count = int(std::min<qsizetype>(shown_cargo_.size(), 500));
    const QSignalBlocker block(cargo_);
    cargo_->setRowCount(count);
    for (int i = 0; i < count; ++i) {
        const auto& d = shown_cargo_.at(i);
        const auto lo = marine_number(d, "low"), hi = marine_number(d, "high");
        const auto range = std::isfinite(lo) && std::isfinite(hi)
                               ? QStringLiteral("%1 – %2").arg(marine_format(lo), marine_format(hi))
                               : marineMissing;
        marine_row(cargo_, i,
                   {marine_text(d, "commodity").isEmpty() ? marine_value(d, "cargo") : marine_text(d, "commodity"),
                    marine_value(d, "origin"), marine_value(d, "destination"), marine_value(d, "quantity"), range,
                    marine_value(d, "unit"), marine_value(d, "status")});
    }
    if (count)
        cargo_->selectRow(0);
    show_cargo();
}

void EnergyMaritime::show_cargo() {
    const int row = cargo_->currentRow();
    if (row < 0 || row >= shown_cargo_.size()) {
        cargo_detail_->setPlainText(tr("Import documentary evidence to see commodity, quantity, confidence and source. "
                                       "Tanker positions alone establish vessel movement."));
        return;
    }
    const auto& d = shown_cargo_.at(row);
    QStringList details;
    for (const auto& [key, label] :
         {qMakePair(QStringLiteral("name"), tr("Vessel")), qMakePair(QStringLiteral("confidence"), tr("Confidence")),
          qMakePair(QStringLiteral("method"), tr("Method")),
          qMakePair(QStringLiteral("conversion_basis"), tr("Conversion")),
          qMakePair(QStringLiteral("source_document"), tr("Document")),
          qMakePair(QStringLiteral("source_url"), tr("Source"))}) {
        if (const auto value = marine_text(d, key); !value.isEmpty())
            details << label + ' ' + value;
    }
    if (std::isfinite(marine_number(d, "reported_quantity")))
        details << tr("Originally reported %1 %2")
                       .arg(marine_value(d, "reported_quantity"), marine_value(d, "reported_unit"));
    for (const auto& [key, label] :
         {qMakePair(QStringLiteral("departure"), tr("Departure")), qMakePair(QStringLiteral("arrival"), tr("Arrival")),
          qMakePair(QStringLiteral("loading_time"), tr("Documented loading")),
          qMakePair(QStringLiteral("discharge_time"), tr("Documented discharge")),
          qMakePair(QStringLiteral("reported_at"), tr("Reported"))})
        if (const auto stamp = marine_stamp(d.value(key)); stamp > 0)
            details << label + ' ' + marine_utc(stamp) + " UTC";
    const auto documents = d.value("documents").toArray();
    if (documents.size() > 1) {
        for (const auto& item : documents) {
            const auto document = item.toObject();
            details << tr("%1 · %2 · %3 %4 · %5")
                           .arg(marine_value(document, "operation"), marine_value(document, "source_document"),
                                marine_value(document, "quantity"), marine_value(document, "unit"),
                                marine_value(document, "source_url"));
        }
    }
    if (const auto ais = marine_text(d, "ais_evidence"); !ais.isEmpty())
        details << ais;
    if (const auto text = marine_text(d, "evidence"); !text.isEmpty())
        details << text;
    cargo_detail_->setPlainText(details.join(QLatin1Char('\n')));
}

void EnergyMaritime::draw_shipping() {
    draw_history();
    draw_cargo();
    const QString term = search_->text().trimmed();
    const auto cutoff = QDateTime::currentSecsSinceEpoch() - marineDelay;
    QVector<QJsonObject> days;
    for (const auto& item : snapshot_.value("daily").toArray()) {
        const auto day = item.toObject(), port = ports_by_id_.value(marine_text(day, "port_id"));
        if (!matches_port(port) ||
            !(marine_text(port, "name") + ' ' + marine_text(day, "date") + ' ' + marine_text(day, "port_id"))
                 .contains(term, Qt::CaseInsensitive))
            continue;
        days.append(day);
    }
    std::sort(days.begin(), days.end(),
              [](const auto& a, const auto& b) { return a.value("date").toString() > b.value("date").toString(); });
    const int day_count = int(std::min<qsizetype>(days.size(), marineRows));
    activity_->setRowCount(day_count);
    for (int i = 0; i < day_count; ++i) {
        const auto& day = days.at(i);
        const auto port = ports_by_id_.value(marine_text(day, "port_id"));
        marine_row(activity_, i,
                   {marine_value(day, "date"), marine_value(port, "name"), marine_value(day, "observed_vessels"),
                    marine_value(day, "observations"), marine_value(day, "arrivals"), marine_value(day, "departures"),
                    marine_value(day, "basis")});
    }
    QMap<QPair<QString, QString>, QVector<QJsonObject>> corridors;
    int accepted = 0;
    const auto legs = snapshot_.value("shipping").toArray();
    for (const auto& item : legs) {
        if (accepted >= marineMaxLegs)
            break;
        const auto leg = item.toObject();
        const auto a = marine_text(leg, "origin"), b = marine_text(leg, "destination");
        const auto departure = marine_stamp(leg.value("departure")), arrival = marine_stamp(leg.value("arrival"));
        if (a.isEmpty() || b.isEmpty() || departure <= 0 || arrival <= departure || arrival > cutoff ||
            !matches_shipment(leg))
            continue;
        if (!(a + ' ' + b + ' ' + marine_text(leg, "name") + ' ' + marine_text(leg, "mmsi"))
                 .contains(term, Qt::CaseInsensitive))
            continue;
        corridors[{a, b}].append(leg);
        ++accepted;
    }
    const QSignalBlocker block(routes_);
    routes_->setRowCount(static_cast<int>(std::min<qsizetype>(corridors.size(), marineRows)));
    route_legs_.clear();
    int row = 0;
    for (auto it = corridors.cbegin(); it != corridors.cend() && row < marineRows; ++it, ++row) {
        const auto& matches = it.value();
        QVector<double> hours;
        QSet<QString> vessels;
        for (const auto& leg : matches) {
            const auto imo = marine_text(leg, "imo");
            const auto id = imo.isEmpty() ? marine_text(leg, "mmsi") : imo;
            if (!id.isEmpty())
                vessels.insert(id);
            hours.append((marine_stamp(leg.value("arrival")) - marine_stamp(leg.value("departure"))) / 3600.);
        }
        std::sort(hours.begin(), hours.end());
        const int mid = static_cast<int>(hours.size() / 2);
        const double median = (hours.at(mid) + hours.at((hours.size() - 1) / 2)) * .5;
        marine_row(routes_, row,
                   {it.key().first, it.key().second, QString::number(matches.size()), QString::number(vessels.size()),
                    marine_format(median)});
        route_legs_.append(matches);
    }
    if (!route_legs_.isEmpty())
        routes_->selectRow(0);
    show_legs();
    route_info_->setText(accepted ? tr("%1 completed port-to-port legs across %2 observed corridors. Cargo and "
                                       "quantity appear when reported.")
                                        .arg(accepted)
                                        .arg(corridors.size())
                                  : tr("%1 port-day observations · 0 completed voyages. A dated departure and later "
                                       "arrival are required to measure a voyage.")
                                        .arg(days.size()));
}

void EnergyMaritime::show_legs() {
    const int row = routes_->currentRow();
    legs_->setRowCount(0);
    if (row < 0 || row >= route_legs_.size())
        return;
    auto matches = route_legs_.at(row);
    std::sort(matches.begin(), matches.end(), [](const auto& a, const auto& b) {
        return marine_stamp(a.value("arrival")) > marine_stamp(b.value("arrival"));
    });
    const int count = static_cast<int>(std::min<qsizetype>(matches.size(), marineRows));
    legs_->setRowCount(count);
    for (int i = 0; i < count; ++i) {
        const auto& e = matches.at(i);
        marine_row(legs_, i,
                   {marine_value(e, "name"), marine_utc(e.value("departure")), marine_utc(e.value("arrival")),
                    marine_value(e, "confidence"), marine_value(e, "cargo"),
                    std::isfinite(marine_number(e, "quantity"))
                        ? marine_value(e, "quantity") + QLatin1Char(' ') + marine_value(e, "unit")
                        : marineMissing,
                    e.value("arrival_with_cargo").isBool()
                        ? (e.value("arrival_with_cargo").toBool() ? tr("Reported yes") : tr("Reported no"))
                        : marineMissing,
                    marine_value(e, "evidence")});
        QStringList proof{marine_value(e, "evidence")};
        for (const auto& field : {"source_document", "source_url"})
            if (const auto value = marine_text(e, field); !value.isEmpty())
                proof << value;
        legs_->item(i, legs_->columnCount() - 1)->setToolTip(proof.join('\n'));
    }
}

} // namespace fincept::screens
