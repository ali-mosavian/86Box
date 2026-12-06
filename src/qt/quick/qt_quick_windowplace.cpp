/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          WindowPlace: a window beside another inside the free area of a
 *          screen, and kept places checked against the screens.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_windowplace.hpp"

#include <QGuiApplication>
#include <QScreen>
#include <QWindow>

#include <algorithm>

namespace {

/* Where an edge of length goes from start, inside first to last; the start
   wins when it doesn't fit */
int
within(int start, int length, int first, int last)
{
    return std::max(first, std::min(start, last + 1 - length));
}

}

WindowPlace::WindowPlace(QObject *parent)
    : QObject(parent)
{
}

QRect
WindowPlace::beside(const QRect &other, const QSize &frameSize, const QRect &available)
{
    const QRect right(QPoint(other.right() + 1 + gap, other.top()), frameSize);
    const QRect left(QPoint(other.left() - gap - frameSize.width(), other.top()), frameSize);
    const QRect wanted = available.contains(right) || !available.contains(left) ? right : left;
    return QRect(QPoint(within(wanted.x(), frameSize.width(), available.left(), available.right()),
                        within(wanted.y(), frameSize.height(), available.top(), available.bottom())),
                 frameSize);
}

bool
WindowPlace::reachable(const QRect &place)
{
    if (place.isEmpty())
        return false;
    const QPoint titleBar(place.center().x(), place.top());
    const auto   screens = QGuiApplication::screens();
    return std::any_of(screens.begin(), screens.end(), [&titleBar](const QScreen *screen) { return screen->availableGeometry().contains(titleBar); });
}

void
WindowPlace::placeBeside(QWindow *window, QWindow *other)
{
    if (!window || !other || !other->screen())
        return;
    /* A window not shown yet has no frame: it gets the other's */
    const QMargins frame = window->frameMargins().isNull() ? other->frameMargins() : window->frameMargins();
    const QRect    place = beside(other->frameGeometry(), window->size().grownBy(frame), other->screen()->availableGeometry());
    window->setPosition(place.topLeft() + QPoint(frame.left(), frame.top()));
}

bool
WindowPlace::overlap(const QWindow *window, const QWindow *other)
{
    return window && other && window->frameGeometry().intersects(other->frameGeometry());
}
