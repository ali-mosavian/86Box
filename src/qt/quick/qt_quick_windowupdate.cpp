/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Sending a window's waiting update now; see
 *          qt_quick_windowupdate.hpp.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_windowupdate.hpp"

#include <QWindow>
#include <qpa/qplatformwindow.h>

void
WindowUpdate::sendNow(QWindow *window)
{
    QPlatformWindow *platform = window ? window->handle() : nullptr;
    /* Sending it marks it sent, which the system's own sending checks */
    if (platform && platform->hasPendingUpdateRequest())
        platform->deliverUpdateRequest();
}
