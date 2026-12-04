#pragma once
// VersionLabel.h — the "Velo Terminal vX.Y.Z" tag in the top-left corner of
// the screens a user meets before the terminal opens: sign-in, sign-up,
// password reset, the PIN lock and first-time setup. It is what support asks
// for first, and these screens are exactly where a user is stuck when they ask.
//
// The text comes from QCoreApplication::applicationVersion(), which main.cpp
// sets from CMake's project(FinceptTerminal VERSION …), so it cannot drift from
// the binary. Styled by the global #dimLabel rule (ThemeManager), not inline.
// Header-only on purpose: no moc and no source-list change.

#include <QCoreApplication>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QString>

namespace fincept::ui {

inline QWidget* make_version_label(QWidget* parent) {
    const QString version = QCoreApplication::applicationVersion();
    auto* header = new QWidget(parent);
    auto* row = new QHBoxLayout(header);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(8);
    auto* icon = new QLabel(header);
    icon->setPixmap(QIcon(QStringLiteral(":/branding/velo-icon.png")).pixmap(QSize(24, 24), header->devicePixelRatioF()));
    row->addWidget(icon);
    auto* label = new QLabel(version.isEmpty() ? QStringLiteral("Velo Terminal")
                                               : QStringLiteral("Velo Terminal v%1").arg(version),
                             header);
    label->setObjectName(QStringLiteral("dimLabel"));
    label->setTextInteractionFlags(Qt::TextSelectableByMouse); // copyable into a support request
    row->addWidget(label);
    return header;
}

} // namespace fincept::ui
