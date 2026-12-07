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

#include <QString>
#include <QStringList>

namespace FramePolicy {

/* The Window frame preference, as the setting keeps it */
enum class Choice { Automatic = 0,
                    System    = 1,
                    Merged    = 2 };

/* What the desktop says about title bars */
struct Desktop {
    /* Its apps draw their own title bars, as GNOME's do */
    bool appsDrawBars = false;
    /* High contrast is on, whose colours only the system's title bar
       takes */
    bool highContrast = false;
    /* Where a desktop such as GNOME puts the window buttons, and what a
       double-click on a title bar does there, in its own words, such as
       "appmenu:minimize,maximize,close" and "toggle-maximize" */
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

/* Whether the desktops a list such as XDG_CURRENT_DESKTOP's name expect
   apps to draw their own bars: GNOME and its relatives */
bool appsDrawBars(const QString &currentDesktops);

/* The desktop the app runs on */
Desktop thisDesktop();

}

#endif
