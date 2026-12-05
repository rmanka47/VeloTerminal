#include "screens/energy_intelligence/EnergyIntelligenceScreen.h"

#include "core/profile/ProfilePaths.h"
#include "python/PythonRunner.h"
#include "screens/energy_intelligence/EnergyMaritime.h"
#include "screens/energy_intelligence/EnergyMarkets.h"
#include "screens/energy_intelligence/EnergyResearchDesk.h"
#include "ui/notifications/NotificationService.h"

#include <QComboBox>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QPointer>
#include <QScrollArea>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>

namespace fincept::screens {
EnergyIntelligenceScreen::EnergyIntelligenceScreen(QWidget* parent) : QWidget(parent) {
    setObjectName("energyIntelligence");
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 6, 8, 6);
    layout->setSpacing(5);
    auto* bar = new QHBoxLayout;
    auto* title = new QLabel(tr("Energy Intelligence"), this);
    auto font = title->font();
    font.setBold(true);
    title->setFont(font);
    sections_ = new QComboBox(this);
    sections_->setObjectName("energySection");
    sections_->setAccessibleName(tr("Energy Intelligence section"));
    sections_->addItem(tr("Energy Overview"), "overview");
    sections_->addItem(tr("Global Tanker Tracker"), "tankers");
    sections_->addItem(tr("Port Intelligence"), "ports");
    sections_->addItem(tr("Oil Supply and Demand"), "fundamentals");
    sections_->addItem(tr("Shipping Analytics"), "shipping");
    sections_->addItem(tr("Energy Markets"), "markets");
    sections_->addItem(tr("Options Intelligence"), "options");
    sections_->addItem(tr("Signal Discovery"), "signals");
    sections_->addItem(tr("Historical Research"), "research");
    sections_->addItem(tr("Alerts"), "alerts");
    bar->addWidget(title);
    bar->addWidget(sections_);
    bar->addStretch();
    layout->addLayout(bar);
    pages_ = new QStackedWidget(this);
    desk_ = new EnergyResearchDesk(pages_);
    maritime_ = new EnergyMaritime(pages_);
    markets_ = new EnergyMarkets(pages_);
    // Each page has its own viewport. A dense filter row in an inactive
    // workspace must never set the minimum width of every other workspace.
    for (QWidget* page : {static_cast<QWidget*>(desk_), static_cast<QWidget*>(maritime_),
                          static_cast<QWidget*>(markets_)}) {
        auto* viewport = new QScrollArea(pages_);
        viewport->setFrameShape(QFrame::NoFrame);
        viewport->setWidgetResizable(true);
        viewport->setWidget(page);
        pages_->addWidget(viewport);
    }
    layout->addWidget(pages_, 1);
    activity_ = new QLabel(this);
    activity_->setWordWrap(true);
    activity_->setTextFormat(Qt::PlainText);
    activity_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(activity_);
    timer_ = new QTimer(this);
    timer_->setTimerType(Qt::VeryCoarseTimer);
    connect(timer_, &QTimer::timeout, this, [this] {
        if (isVisible() && !busy_)
            request("scheduled", {});
    });
    connect(desk_, &EnergyResearchDesk::requested, this, &EnergyIntelligenceScreen::request);
    connect(maritime_, &EnergyMaritime::requested, this, &EnergyIntelligenceScreen::request);
    connect(markets_, &EnergyMarkets::requested, this, &EnergyIntelligenceScreen::request);
    connect(sections_, &QComboBox::currentIndexChanged, this, &EnergyIntelligenceScreen::change_page);
    profile_ = ProfilePaths::profile_root();
    change_page();
}
bool EnergyIntelligenceScreen::open_section(const QString& section, const QString&) {
    auto i = sections_->findData(section);
    if (i < 0)
        return false;
    sections_->setCurrentIndex(i);
    return true;
}
void EnergyIntelligenceScreen::change_page() {
    ++generation_;
    queue_.removeIf([](const Job& pending) { return pending.action == "fred_snapshot"; });
    auto s = sections_->currentData().toString();
    activity_->clear();
    if (s == "tankers" || s == "ports" || s == "shipping") {
        pages_->setCurrentIndex(1);
        maritime_->set_section(s);
    } else if (s == "markets" || s == "options") {
        pages_->setCurrentIndex(2);
        markets_->set_section(s);
    } else {
        pages_->setCurrentIndex(0);
        desk_->set_section(s);
    }
}
void EnergyIntelligenceScreen::request(const QString& action, const QJsonObject& args) {
    const auto fail = [&](const QString& message) {
        activity_->setText(message);
        const QJsonObject error{{"error", message}};
        if (action.startsWith("maritime"))
            maritime_->accept(action, error);
        else if (action.startsWith("market_"))
            markets_->accept(action, error);
        else
            desk_->accept(action, error);
    };
    if (profile_.isEmpty() || profile_ != ProfilePaths::profile_root()) {
        fail(tr("Open Energy Intelligence again in the active Velo profile."));
        return;
    }
    const auto section = sections_->currentData().toString();
    if (queue_.size() >= 12) {
        fail(tr("Requests are queued. Wait for the current operation to finish."));
        return;
    }
    if (!queue_.isEmpty() && queue_.back().action == action && queue_.back().args == args &&
        queue_.back().section == section)
        return;
    if (action == "fred_snapshot" && busy_) {
        fail(tr("Wait for the current operation before requesting FRED."));
        return;
    }
    queue_.enqueue({action, args, section, generation_});
    start_next();
}
void EnergyIntelligenceScreen::start_next() {
    if (busy_ || queue_.isEmpty())
        return;
    busy_ = true;
    const auto job = queue_.dequeue();
    activity_->setText(tr("Working · %1").arg(job.action));
    python::PythonRunner::RunOptions options;
    options.credential_allowlist = QStringList{};
    options.max_output_bytes = 20 * 1024 * 1024;
    options.timeout_ms = 180000;
    options.stdin_data =
        QJsonDocument(QJsonObject{{"action", job.action}, {"args", job.args}}).toJson(QJsonDocument::Compact);
    auto db = QDir(profile_).filePath("energy/energy.sqlite");
    QPointer<EnergyIntelligenceScreen> guard(this);
    python::PythonRunner::instance().run_with_options(
        "energy_intelligence/worker.py", {"--db", db}, options,
        [guard, action = job.action, section = job.section, generation = job.generation,
         revision = job.args.value("view_revision")](python::PythonResult r) {
            if (!guard)
                return;
            auto* self = guard.data();
            self->busy_ = false;
            if (self->profile_ != ProfilePaths::profile_root()) {
                self->queue_.clear();
                self->activity_->setText(tr("Active profile changed. Reopen this workspace."));
                return;
            }
            auto doc = QJsonDocument::fromJson(r.output.toUtf8());
            auto data = doc.object();
            if (!r.success || !doc.isObject())
                data = {{"error", r.error.isEmpty() ? tr("Worker returned no usable data.") : r.error.left(600)}};
            if (data.contains("energy_error"))
                data = {{"error", data.value("energy_error")}};
            if (action == "fred_snapshot" && data.contains("error"))
                data = {
                    {"error",
                     tr("FRED lookup failed. Check your personal API key, selected series and network connection.")}};
            if (!revision.isUndefined())
                data.insert("view_revision", revision);
            if (data.contains("schedule")) {
                int minutes = data.value("schedule").toString().toInt();
                if (minutes > 0)
                    self->timer_->start(minutes * 60000);
                else
                    self->timer_->stop();
            }
            for (auto n : data.value("notifications").toArray())
                ui::ToastService::instance().post(ui::ToastService::Severity::Info, n.toString(), "Energy Intelligence",
                                                  self->window());
            if (action.startsWith("maritime"))
                self->maritime_->accept(action, data);
            else if (action.startsWith("market_"))
                self->markets_->accept(action, data);
            else if (self->generation_ == generation && self->sections_->currentData().toString() == section &&
                     action != "scheduled") {
                self->desk_->accept(action, data);
            }
            if (self->generation_ == generation)
                self->activity_->setText(data.value("error").toString());
            self->start_next();
        });
}
} // namespace fincept::screens
