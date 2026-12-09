/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The keys that open a window's menu bar from the keyboard.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_menubarkeys.hpp"

#include <QKeyEvent>

MenuBarKeys::MenuBarKeys(QObject *parent)
    : QObject(parent)
{
}

void
MenuBarKeys::setWindow(QWindow *window)
{
    if (window == target)
        return;
    if (target)
        target->removeEventFilter(this);
    target = window;
    if (target)
        target->installEventFilter(this);
    altAlone = false;
    emit windowChanged();
}

void
MenuBarKeys::setEnabled(bool enabled)
{
    if (enabled == on)
        return;
    on       = enabled;
    altAlone = false;
    emit enabledChanged();
}

bool
MenuBarKeys::eventFilter(QObject *watched, QEvent *event)
{
    if ((watched != target) || !on)
        return false;

    switch (event->type()) {
        case QEvent::KeyPress: {
            const auto *key = static_cast<QKeyEvent *>(event);
            /* Held down, Alt repeats; any other key ends Alt alone */
            if (key->key() != Qt::Key_Alt)
                altAlone = false;
            else if (!key->isAutoRepeat())
                altAlone = true;
            if ((key->key() == Qt::Key_F10) && ((key->modifiers() & ~Qt::KeypadModifier) == Qt::NoModifier)) {
                emit activated();
                return true;
            }
            break;
        }
        case QEvent::KeyRelease: {
            const auto *key = static_cast<QKeyEvent *>(event);
            if ((key->key() == Qt::Key_Alt) && altAlone && !key->isAutoRepeat()) {
                altAlone = false;
                emit activated();
                return true;
            }
            break;
        }
        /* A click or leaving the window while Alt is down is not Alt alone */
        case QEvent::MouseButtonPress:
        case QEvent::FocusOut:
        case QEvent::Wheel:
            altAlone = false;
            break;
        default:
            break;
    }
    return false;
}
