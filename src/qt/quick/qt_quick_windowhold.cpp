/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          WindowHold: a window held at one size, or let go down to its
 *          smallest, in one step each time.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_windowhold.hpp"

namespace {

/* QWINDOWSIZE_MAX, a window's largest size: not in Qt GUI's own headers */
constexpr int unlimited = (1 << 24) - 1;

}

WindowHold::WindowHold(QObject *parent)
    : QObject(parent)
{
}

void
WindowHold::setWindow(QWindow *window)
{
    if (target == window)
        return;
    target = window;
    apply();
    emit windowChanged();
}

void
WindowHold::setSize(const QSize &size)
{
    if (held == size)
        return;
    held = size;
    apply();
    emit sizeChanged();
}

void
WindowHold::setSmallest(const QSize &size)
{
    if (least == size)
        return;
    least = size;
    apply();
    emit smallestChanged();
}

void
WindowHold::apply()
{
    if (!target)
        return;
    if (held.isEmpty()) {
        target->setMaximumSize(QSize(unlimited, unlimited));
        target->setMinimumSize(least);
        return;
    }
    /* Limits around the old size and the new one first: Qt fits a window
       into its limits as they change, which would size it in between */
    const QSize now = target->size();
    target->setMinimumSize(now.boundedTo(held));
    target->setMaximumSize(now.expandedTo(held));
    target->resize(held);
    target->setMinimumSize(held);
    target->setMaximumSize(held);
}
