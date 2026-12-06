/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Light or dark for the Qt Quick UI, from the color_scheme setting
 *          and, when it follows the system, the system's scheme. Theme.qml
 *          picks its colors by it.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_appearance.hpp"

#include "qt_quick_colorscheme.hpp"

#include <QEvent>
#include <QGuiApplication>
#include <QPalette>
#include <QStyleHints>

Appearance::Appearance(QObject *parent)
    : QObject(parent)
{
    connect(ColorSchemeSetting::instance(), &ColorSchemeSetting::changed, this, &Appearance::refresh);
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, &Appearance::refresh);
#endif
    /* Before 6.5 a new system palette is the only sign of a new system scheme */
    qApp->installEventFilter(this);

    refresh();
}

int
Appearance::scheme() const
{
    return ColorSchemeSetting::instance()->scheme();
}

void
Appearance::setScheme(int scheme)
{
    ColorSchemeSetting::instance()->setScheme(scheme);
}

void
Appearance::refresh()
{
    switch (ColorSchemeSetting::instance()->scheme()) {
        case ColorSchemeSetting::Light:
            isDark = false;
            break;
        case ColorSchemeSetting::Dark:
            isDark = true;
            break;
        default:
            isDark = systemIsDark();
            break;
    }

    /* The scheme property changes with the setting even when the colors stay */
    emit changed();
}

bool
Appearance::systemIsDark()
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    const Qt::ColorScheme hint = QGuiApplication::styleHints()->colorScheme();
    if (hint != Qt::ColorScheme::Unknown)
        return hint == Qt::ColorScheme::Dark;
#endif
    /* Without a hint, a window darker than its text is a dark one */
    const QPalette palette = QGuiApplication::palette();
    return palette.color(QPalette::Window).lightness() < palette.color(QPalette::WindowText).lightness();
}

bool
Appearance::eventFilter(QObject *watched, QEvent *event)
{
    if ((watched == qApp) && (event->type() == QEvent::ApplicationPaletteChange)
        && (ColorSchemeSetting::instance()->scheme() == ColorSchemeSetting::System))
        refresh();

    return QObject::eventFilter(watched, event);
}
