/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The machine's input on X11, Wayland and the framebuffer: keys
 *          by xkbcommon or evdev codes, and the desktop's shortcuts held by
 *          a keyboard grab on X11 or the compositor's inhibitor on Wayland.
 *          See qt_machine_hostinput.hpp.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_hostinput.hpp"

#include <QGuiApplication>
#include <QKeyEvent>
#include <QWindow>

#include "evdev_keyboard.hpp"
#ifdef XKBCOMMON
#    include "xkbcommon_keyboard.hpp"
#endif
#ifdef WAYLAND
#    include "wl_mouse.hpp"
#endif

namespace {

bool
platformIs(const char *name)
{
    return QGuiApplication::platformName().contains(QLatin1String(name));
}

class UnixInput final : public HostInput {
public:
    Key key(const QKeyEvent *event) override
    {
#ifdef XKBCOMMON
        if (xkbcommon_keymap)
            return { xkbcommon_translate(event->nativeScanCode()) };
#endif
        return { evdev_translate(event->nativeScanCode() - 8) };
    }

    void takeSystemKeys(QWindow *window, bool take) override
    {
#ifdef WAYLAND
        /* The compositor holds them back while the window has the keyboard */
        if (platformIs("wayland")) {
            if (take)
                wl_keyboard_grab(window);
            else
                wl_keyboard_ungrab();
            return;
        }
#endif
        /* X11 has no inhibitor: the window takes the whole keyboard while
           it is the active one */
        if (platformIs("xcb"))
            window->setKeyboardGrabEnabled(take && window->isActive());
    }
};

}

std::unique_ptr<HostInput>
HostInput::make(std::function<bool()>)
{
    return std::make_unique<UnixInput>();
}
