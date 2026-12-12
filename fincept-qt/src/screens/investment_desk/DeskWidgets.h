#pragma once
#include "ui/widgets/FlowLayout.h"

#include <QAbstractItemView>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace fincept::screens::desk {

inline QString display(const QJsonValue& v) {
    if (v.isNull() || v.isUndefined())
        return QObject::tr("Unavailable");
    if (v.isString())
        return v.toString();
    if (v.isBool())
        return v.toBool() ? QObject::tr("Yes") : QObject::tr("No");
    if (v.isDouble())
        return QString::number(v.toDouble(), 'g', 12);
    return QString::fromUtf8(
        (v.isArray() ? QJsonDocument(v.toArray()) : QJsonDocument(v.toObject())).toJson(QJsonDocument::Compact));
}

inline QLabel* label(const QString& text, QWidget* parent, const char* id = nullptr) {
    auto* w = new QLabel(text, parent);
    w->setTextFormat(Qt::PlainText);
    w->setWordWrap(true);
    w->setTextInteractionFlags(Qt::TextSelectableByMouse);
    if (id)
        w->setObjectName(QString::fromLatin1(id));
    return w;
}

inline QPushButton* button(const QString& text, const char* id, QWidget* parent) {
    auto* w = new QPushButton(text, parent);
    w->setObjectName(QString::fromLatin1(id));
    return w;
}

inline ui::FlowLayout* toolbar(QVBoxLayout* parent) {
    auto* w = new QWidget(parent->parentWidget());
    auto* row = new ui::FlowLayout(w, 6, 4);
    row->set_compact_hint(true);
    parent->addWidget(w);
    return row;
}

inline QTableWidget* table(const char* id, QWidget* parent) {
    auto* t = new QTableWidget(parent);
    t->setObjectName(QString::fromLatin1(id));
    t->setSelectionMode(QAbstractItemView::SingleSelection);
    t->setSelectionBehavior(QAbstractItemView::SelectRows);
    t->setEditTriggers(QAbstractItemView::NoEditTriggers);
    t->setAlternatingRowColors(true);
    t->setWordWrap(false);
    t->verticalHeader()->hide();
    t->verticalHeader()->setDefaultSectionSize(24);
    t->horizontalHeader()->setDefaultSectionSize(118);
    t->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    t->setMinimumHeight(135);
    return t;
}

inline void fill(QTableWidget* table, const QJsonArray& rows, QStringList columns, bool extra = false) {
    if (extra) {
        for (const auto& item : rows) {
            const auto record = item.toObject();
            for (auto it = record.begin(); it != record.end(); ++it)
                if (!columns.contains(it.key()))
                    columns << it.key();
        }
    }
    const auto index = table->currentRow();
    table->clear();
    table->setColumnCount(columns.size());
    QStringList labels;
    for (auto key : columns)
        labels << key.replace('_', ' ');
    table->setHorizontalHeaderLabels(labels);
    const auto fm = table->horizontalHeader()->fontMetrics();
    for (qsizetype j = 0; j < columns.size(); ++j) {
        const int needed = fm.horizontalAdvance(labels.at(j)) + 24;
        if (table->columnWidth(j) < needed)
            table->setColumnWidth(j, needed);
    }
    const auto visible = std::min<qsizetype>(rows.size(), 2000);
    table->setRowCount(visible);
    for (qsizetype i = 0; i < visible; ++i) {
        const auto record = rows[i].toObject();
        for (qsizetype j = 0; j < columns.size(); ++j) {
            auto* cell = new QTableWidgetItem(display(record.value(columns[j])));
            cell->setToolTip(cell->text());
            if (j == 0)
                cell->setData(Qt::UserRole, record);
            table->setItem(i, j, cell);
        }
    }
    table->setToolTip(QObject::tr("Showing %1 of %2 returned rows").arg(visible).arg(rows.size()));
    if (visible)
        table->selectRow(std::clamp(index, 0, int(visible) - 1));
}

inline QWidget* scroll(QWidget* page) {
    auto* viewport = new QScrollArea;
    viewport->setFrameShape(QFrame::NoFrame);
    viewport->setWidgetResizable(true);
    viewport->setWidget(page);
    return viewport;
}
} // namespace fincept::screens::desk
