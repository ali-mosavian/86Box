/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          PointerWatch; see qt_quick_pointerwatch.hpp.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_pointerwatch.hpp"

#include <QEnterEvent>
#include <QMouseEvent>

PointerWatch::PointerWatch(QObject *parent)
    : QObject(parent)
{
}

void
PointerWatch::setWindow(QWindow *window)
{
    if (window == target)
        return;
    if (target)
        target->removeEventFilter(this);
    target = window;
    if (target)
        target->installEventFilter(this);
    setInside(false);
    emit windowChanged();
}

bool
PointerWatch::eventFilter(QObject *watched, QEvent *event)
{
    if (watched != target)
        return false;
    switch (event->type()) {
        case QEvent::Enter:
            setPosition(static_cast<QEnterEvent *>(event)->position());
            setInside(true);
            break;
        case QEvent::Leave:
            setInside(false);
            break;
        case QEvent::MouseMove:
            setPosition(static_cast<QMouseEvent *>(event)->position());
            setInside(true);
            break;
        default:
            break;
    }
    return false;
}

void
PointerWatch::setInside(bool inside)
{
    if (inside == in)
        return;
    in = inside;
    emit insideChanged();
}

void
PointerWatch::setPosition(const QPointF &position)
{
    if (position == at)
        return;
    at = position;
    emit positionChanged();
}
