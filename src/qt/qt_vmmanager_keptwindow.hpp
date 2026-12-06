/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The Library window's place, size and list width as the manager's
 *          settings keep them, in the keys and the form the old manager
 *          window wrote. The Library reads and writes them.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_VMMANAGER_KEPTWINDOW_HPP
#define QT_VMMANAGER_KEPTWINDOW_HPP

#include <QRect>
#include <QString>

#include <optional>

namespace KeptWindow {

/* The window's place and size while not maximised, whether it was, and
   the list's width beside the detail, 0 for its own */
struct Kept {
    QRect place;
    bool  maximized = false;
    int   listWidth = 0;
};

/* The values of the keys window_coordinates ("x, y, width, height"),
   window_maximized ("1" or empty) and window_splitter ("list, detail") */
struct Keys {
    QString coordinates;
    QString maximized;
    QString splitter;
};

/* What the keys keep; nothing while no place reads from them */
std::optional<Kept> read(const Keys &keys);
Keys                write(const Kept &kept);

}

#endif
