/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          PointerGrab, how the host's pointer is held while the guest has
 *          the mouse, and where the guest's mouse movement comes from then:
 *          XInput 2 on X11, the relative pointer on Wayland, evdev on a
 *          bare framebuffer, or the window's own pointer moves.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_MACHINE_POINTER_HPP
#define QT_MACHINE_POINTER_HPP

#include <QPoint>
#include <QRect>

#include <memory>

class QWindow;

class PointerGrab {
public:
    virtual ~PointerGrab() = default;

    /* The way for this platform: raw input on Windows, the Cocoa event
       filter on macOS, the window's own moves on Haiku; elsewhere the one
       EMU86BOX_MOUSE names: "xinput2", "wayland", "evdev" or "qt" */
    static std::unique_ptr<PointerGrab> make();

    /* Holds the pointer hidden in a window, on the guest's screen there (in
       the window's coordinates): a click is the guest's, never the bars' */
    virtual void capture(QWindow *window, const QRect &screen) = 0;
    virtual void release()                                     = 0;

    /* The window's pointer moved while captured, to a point in it; the
       screen is where it is now. Returns whether the move is used up. */
    virtual bool moved(QWindow *window, const QRect &screen, const QPoint &at) = 0;
    /* The pointer left the screen while captured */
    virtual void left(QWindow *window, const QRect &screen) = 0;
    /* Whether the guest's mouse buttons and wheel come from somewhere other
       than the window while captured */
    virtual bool takesButtons() const { return false; }
};

#endif
