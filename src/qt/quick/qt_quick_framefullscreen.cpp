/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The full-screen control on a window's frame; see
 *          qt_quick_framefullscreen.hpp. Following the window is here; the
 *          macOS side, which watches the green button and full screen, is
 *          in qt_quick_framefullscreen_macos.mm.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_framefullscreen.hpp"

#include <QPlatformSurfaceEvent>

FrameFullScreen::FrameFullScreen(QObject *parent)
    : QObject(parent)
{
}

FrameFullScreen::~FrameFullScreen()
{
    giveBack();
}

void
FrameFullScreen::setWindow(QWindow *window)
{
    if (window == target)
        return;
    if (target) {
        target->removeEventFilter(this);
        disconnect(target, nullptr, this, nullptr);
        giveBack();
    }
    target = window;
    if (target) {
        target->installEventFilter(this);
        /* Going in or out of full screen, the system may make the frame anew */
        connect(target, &QWindow::windowStateChanged, this, &FrameFullScreen::take);
        connect(target, &QWindow::windowStateChanged, this, &FrameFullScreen::measure);
        if (target->handle())
            take();
    }
    measure();
    emit windowChanged();
}

void
FrameFullScreen::measure()
{
    const qreal now = (target && target->handle() && (target->windowStates() & Qt::WindowFullScreen)) ? systemCover() : 0;
    if (qFuzzyCompare(now + 1, covered + 1))
        return;
    covered = now;
    emit coveredTopChanged();
}

bool
FrameFullScreen::eventFilter(QObject *watched, QEvent *event)
{
    if ((watched == target) && (event->type() == QEvent::PlatformSurface)) {
        if (static_cast<QPlatformSurfaceEvent *>(event)->surfaceEventType() == QPlatformSurfaceEvent::SurfaceCreated)
            take();
        else
            giveBack();
    }
    return false;
}

#ifndef Q_OS_MACOS
void
FrameFullScreen::take()
{
    /* Only macOS has a full-screen control on the frame */
}

void
FrameFullScreen::giveBack()
{
}

qreal
FrameFullScreen::systemCover() const
{
    /* The window fills the screen by itself */
    return 0;
}
#endif
