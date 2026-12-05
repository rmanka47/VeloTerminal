#pragma once
#include "screens/common/ISectionLinked.h"

#include <QJsonObject>
#include <QQueue>
#include <QWidget>
class QComboBox;
class QLabel;
class QStackedWidget;
class QTimer;
namespace fincept::screens {
class EnergyMaritime;
class EnergyMarkets;
class EnergyResearchDesk;
class EnergyIntelligenceScreen : public QWidget, public ISectionLinked {
    Q_OBJECT
  public:
    explicit EnergyIntelligenceScreen(QWidget* parent = nullptr);
    bool open_section(const QString& section, const QString& focus = {}) override;

  private:
    struct Job {
        QString action;
        QJsonObject args;
        QString section;
        quint64 generation;
    };
    void change_page();
    void request(const QString& action, const QJsonObject& args);
    void start_next();
    QQueue<Job> queue_;
    bool busy_ = false;
    QString profile_;
    quint64 generation_ = 0;
    QComboBox* sections_;
    QStackedWidget* pages_;
    QLabel* activity_;
    QTimer* timer_;
    EnergyMaritime* maritime_;
    EnergyMarkets* markets_;
    EnergyResearchDesk* desk_;
};
} // namespace fincept::screens
