/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          FramePolicy, whether a window's own top bar is its title bar
 *          (the merged frame) or sits under the system's: by the Window
 *          frame preference, the system, and what the desktop expects.
 *          WindowFrame asks it for each window as the window opens.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_FRAMEPOLICY_HPP
#define QT_QUICK_FRAMEPOLICY_HPP

#include "qt_host_system.hpp"

#include <QPointF>
#include <QRectF>
#include <QString>
#include <QStringList>

namespace FramePolicy {

/* The Window frame preference, as the setting keeps it */
enum class Choice { Automatic = 0,
                    System    = 1,
                    Merged    = 2 };

/* What the desktop says about title bars */
struct Desktop {
    /* High contrast is on, whose colours only the system's title bar
       takes */
    bool highContrast = false;
    /* Where the desktop puts the window buttons, and what a double-click
       on a title bar does there, in GNOME's words, such as
       "appmenu:minimize,maximize,close" and "toggle-maximize"; read from
       GNOME's settings where the desktop keeps them there */
    QString buttonLayout      = QStringLiteral(":minimize,maximize,close");
    QString doubleClickAction = QStringLiteral("toggle-maximize");
};

/* The window buttons a layout puts at a bar's left and at its right */
struct Buttons {
    QStringList left;
    QStringList right;
};

/* The choice a setting's value holds; one out of range is Automatic */
Choice choice(int setting);

/* Whether a window's top bar is its title bar. canMerge says whether this
   build merges on the system at all, such as when its native piece
   starts. */
bool merged(Choice choice, Host::System system, const Desktop &desktop, bool canMerge);

/* The window buttons a layout such as GNOME's names, at each end: what is
   not a button, such as its app menu, is left out */
Buttons buttons(const QString &layout);

/* Whether the desktops a list such as XDG_CURRENT_DESKTOP's name keep their
   window buttons and title bar double-click in GNOME's settings: GNOME and
   its relatives */
bool followsGnomeSettings(const QString &currentDesktops);

/* The desktop the app runs on */
Desktop thisDesktop();

/* What a point in a merged window's top is, where the system leaves the
   caption's work to the app, as Windows does once the caption is client
   area: the top edge still resizes the window, Beigebox's maximise button
   stands for the system's (Windows opens its snap layouts over it), and
   the rest is the bar's */
enum class Hit { Bar,
                 TopEdge,
                 Maximize };

/* At a point in the window, with the top edge's depth (0 where the window
   does not resize, as when maximised) and where the maximise button is */
Hit hit(const QPointF &at, qreal edge, const QRectF &maximize);
}

#endif
