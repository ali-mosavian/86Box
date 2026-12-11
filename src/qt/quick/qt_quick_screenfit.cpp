/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ScreenFit: the placing of a guest's picture in a window's room,
 *          as the old renderers placed it.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_screenfit.hpp"

#include <cmath>

namespace ScreenFit {

namespace {

    /* Makes a side a whole multiple of the picture's side when larger, else a
       whole fraction of it */
    double
    whole(double side, double picture)
    {
        if (side > picture)
            return picture * std::floor(side / picture);
        return picture / std::ceil(picture / side);
    }

    /* The largest box of ratio inside the room */
    QSizeF
    fitted(double width, double height, double ratio)
    {
        if (ratio <= width / height)
            return { height * ratio, height };
        return { width, width / ratio };
    }

    QRect
    centred(double width, double height, double w, double h)
    {
        return QRect(int((width - w) / 2.0), int((height - h) / 2.0), int(w), int(h));
    }

}

QRect
place(const QSize &area, const QSize &frame, Fill fill, qreal shape, int snap, const QSize &largest)
{
    /* The room is the largest size, centred, or the largest box of its
       shape in a smaller area; the picture goes in that room */
    if (!largest.isEmpty() && !area.isEmpty() && area != largest) {
        const bool   larger = area.width() >= largest.width() && area.height() >= largest.height();
        const QSizeF room   = larger ? QSizeF(largest)
                                     : fitted(area.width(), area.height(), double(largest.width()) / largest.height());
        const QRect  box    = centred(area.width(), area.height(), room.width(), room.height());
        return place(box.size(), frame, fill, shape, snap).translated(box.topLeft());
    }

    const double width         = area.width();
    const double height        = area.height();
    const double pictureWidth  = frame.width();
    double       pictureHeight = frame.height();

    QRect placed;
    if (area.isEmpty() || frame.isEmpty())
        placed = QRect(QPoint(0, 0), area);
    else if (snap > 0 && area.width() >= frame.width() && area.width() - frame.width() <= snap
             && area.height() >= frame.height() && area.height() - frame.height() <= snap)
        placed = QRect(QPoint(0, 0), frame);
    else {
        const bool   ownShape = shape <= 0;
        const double ratio    = ownShape ? pictureWidth / pictureHeight : shape;

        switch (fill) {
            case Shape:
                {
                    const QSizeF box = fitted(width, height, ratio);
                    placed           = centred(width, height, box.width(), box.height());
                    break;
                }
            case Whole:
                {
                    if (!ownShape)
                        pictureHeight = pictureWidth / ratio;
                    const QSizeF box = fitted(width, height, ratio);
                    placed           = centred(width, height, whole(box.width(), pictureWidth),
                                               whole(box.height(), pictureHeight));
                    break;
                }
            case WholeLines:
                {
                    const double h = whole(ratio <= width / height ? height : width / ratio, pictureHeight);
                    placed         = centred(width, height, std::round(h * ratio), h);
                    break;
                }
            case Native:
                {
                    if (!ownShape)
                        pictureHeight = std::round(pictureWidth / ratio);
                    placed = QRect(int(std::floor((width - pictureWidth) / 2.0)),
                                   int(std::floor((height - pictureHeight) / 2.0)), int(pictureWidth),
                                   int(pictureHeight));
                    break;
                }
            case Stretch:
            default:
                placed = QRect(QPoint(0, 0), area);
                break;
        }
    }

    if (placed.width() == 0)
        placed.setWidth(256);
    if (placed.height() == 0)
        placed.setHeight(256);
    return placed;
}

QSize
logicalSize(const QSize &pixels, qreal ratio)
{
    if (ratio <= 0)
        return pixels;

    /* A window is a whole number of device pixels, but what is drawn into it
       covers the size multiplied out, so the rounding can't be counted on */
    const auto side = [ratio](int count) {
        int size = int(count / ratio);
        while (size * ratio < count - 0.001)
            size++;
        return size;
    };
    return { side(pixels.width()), side(pixels.height()) };
}

}
