#pragma once

#include <QHash>
#include <QJsonObject>
#include <QWidget>

class QCheckBox;
class QBoxLayout;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QPlainTextEdit;
class QSlider;
class QStackedWidget;
class QTableWidget;
class QTabWidget;
class QTimer;
namespace fincept::ui {
class WorldMapWidget;
}

namespace fincept::screens {

class EnergyMaritime final : public QWidget {
    Q_OBJECT
  public:
    explicit EnergyMaritime(QWidget* parent = nullptr);
    void set_section(const QString& slug);
    void accept(const QString& action, const QJsonObject& result);

  signals:
    void requested(const QString& action, const QJsonObject& args);

  protected:
    void hideEvent(QHideEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

  private:
    struct Fix {
        qint64 time;
        int segment;
        double lat, lon, speed, course, heading;
    };
    struct Vessel {
        QString id, name, region, search;
        QJsonObject info;
        QVector<Fix> fixes;
    };

    QWidget* build_tracker();
    QWidget* build_ports();
    QWidget* build_shipping();
    void choose_archive();
    void request(const QString& action, const QJsonObject& args = {});
    void apply_snapshot(const QJsonObject& snapshot);
    void render_section(bool reframe);
    void draw_fleet(bool reframe);
    void select_vessel(int index);
    void draw_ports();
    void show_calls();
    void draw_shipping();
    void show_legs();
    void draw_cargo();
    void show_cargo();
    void draw_history();
    void stop_playback();
    void arrange_toolbars(int width);
    const Fix* fix_at(const Vessel& vessel) const;
    bool matches_region(const QString& id) const;
    bool matches_location(double lat, double lon) const;
    bool matches_port(const QJsonObject& port) const;
    bool matches_shipment(const QJsonObject& leg) const;

    QVector<QBoxLayout*> toolbar_rows_;
    QStackedWidget* pages_;
    QLineEdit* search_;
    QComboBox* region_;
    QLabel *coverage_, *source_, *fleet_info_, *vessel_info_, *port_info_, *route_info_, *time_label_;
    QPushButton *open_, *import_, *play_;
    QComboBox* map_mode_;
    QCheckBox* ports_layer_;
    QSlider* time_;
    QTimer* timer_;
    ui::WorldMapWidget* map_;
    QCheckBox* reference_ports_;
    QTabWidget* shipping_tabs_;
    QPushButton* import_cargo_;
    QPlainTextEdit* cargo_detail_;
    QTableWidget *activity_, *cargo_, *history_;
    QTableWidget *fleet_, *ports_, *calls_, *routes_, *legs_;
    QString section_, pending_, selected_;
    QJsonObject snapshot_;
    QHash<QString, QJsonObject> ports_by_id_;
    QVector<Vessel> vessels_;
    QVector<qint64> frames_;
    QVector<int> shown_vessels_;
    QVector<QVector<int>> density_members_;
    QVector<QJsonObject> shown_ports_, shown_cargo_;
    QVector<QVector<QJsonObject>> route_legs_;
    bool loaded_ = false;
};

} // namespace fincept::screens
