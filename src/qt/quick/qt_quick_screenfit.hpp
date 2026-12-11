/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ScreenFit, where a guest's picture goes in the room a window
 *          gives it: stretched, kept to a shape, scaled by whole steps or
 *          at its own size. GuestScreen draws by it; the tests check it.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_SCREENFIT_HPP
#define QT_QUICK_SCREENFIT_HPP

#include <QObject>
#include <QRect>
#include <QSize>
#include <QtQml/qqmlregistration.h>

namespace ScreenFit {
Q_NAMESPACE
QML_ELEMENT

/* How a picture fills the room it is drawn in */
enum Fill {
    /* All of the room, whatever the shape */
    Stretch,
    /* The largest box of the shape, centred */
    Shape,
    /* Like Shape, each side a whole multiple or fraction of the picture's */
    Whole,
    /* The height a whole multiple of the picture's lines, the width from
       the shape: every guest line gets the same number of host lines */
    WholeLines,
    /* At the picture's own size, with the shape's height, centred; a
       picture larger than the room is cut at its edges */
    Native,
};
Q_ENUM_NS(Fill)

/* Where a picture of frame pixels goes in a room of area pixels. shape is
   the width over the height to keep, or 0 for the picture's own. A room at
   most snap pixels larger than the picture on each side shows it at its own
   size in the corner, so a window sized to the picture never stretches it
   by a pixel it could not avoid. A largest size, where given, bounds the
   room: centred in a larger area, and in its shape in a smaller one, so a
   picture at a size of its own, such as 2x, keeps it in a maximised window.
   An empty side becomes 256 pixels. */
QRect place(const QSize &area, const QSize &frame, Fill fill, qreal shape = 0, int snap = 0,
            const QSize &largest = {});

/* The size in device-independent pixels that covers pixels device pixels at
   a pixel ratio, rounded so it never comes out a pixel short */
QSize logicalSize(const QSize &pixels, qreal ratio);
}

#endif
