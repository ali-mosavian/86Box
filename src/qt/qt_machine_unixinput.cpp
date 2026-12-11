/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The machine's input on X11, Wayland and the framebuffer: keys
 *          by xkbcommon or evdev codes, read on a thread of their own on
 *          X11 and from the window elsewhere, and the desktop's shortcuts
 *          held by a keyboard grab on X11 or the compositor's inhibitor on
 *          Wayland. See qt_machine_hostinput.hpp.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_hostinput.hpp"

#include <QGuiApplication>
#include <QKeyEvent>
#include <QWindow>

#include <algorithm>
#include <memory>

#include "evdev_keyboard.hpp"
#include "qt_machine_keyfeed.hpp"
#include "qt_machine_x11keys.hpp"
#ifdef XKBCOMMON
#    include <xkbcommon/xkbcommon.h>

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

/* The scan code of each X key code, from the keyboard's key names where
   xkbcommon knows them */
X11Keys::Codes
keyCodes()
{
    X11Keys::Codes codes {};
    for (uint32_t keycode = 8; keycode < codes.size(); keycode++) {
#ifdef XKBCOMMON
        if (xkbcommon_keymap) {
            codes[keycode] = xkbcommon_lookup(keycode);
            continue;
        }
#endif
        codes[keycode] = evdev_translate(keycode - 8);
    }
    return codes;
}

class UnixInput final : public HostInput {
public:
    explicit UnixInput(const Guest &guest)
        : feed(*guest.keyboard, guest.rules)
    {
        if (!platformIs("xcb"))
            return;
        codes = keyCodes();
        keys  = std::make_unique<X11Keys>(feed, guest.hasKeyboard);
        if (!keys->start(codes))
            keys.reset();
    }

    Key key(const QKeyEvent *event) override
    {
#ifdef XKBCOMMON
        if (xkbcommon_keymap)
            return { xkbcommon_translate(event->nativeScanCode()) };
#endif
        return { evdev_translate(event->nativeScanCode() - 8) };
    }

    bool sendsKey(const QKeyEvent *) const override { return keys != nullptr; }

    void setCommands(const QList<QKeySequence> &commands) override
    {
        if (keys)
            feed.setCommands(KeyCommands(commands, [this](Qt::Key key) { return layoutCodes(key); }));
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

private:
    /* The keys that type a character on the keyboard's layout */
    QList<uint16_t> layoutCodes(Qt::Key key) const
    {
        QList<uint16_t> found;
#ifdef XKBCOMMON
        auto *keymap = static_cast<xkb_keymap *>(xkbcommon_keymap);
        if (!keymap || (key >= Qt::Key_Escape))
            return found;
        const xkb_keysym_t wanted = xkb_utf32_to_keysym(uint32_t(key));
        for (uint32_t keycode = 8; keycode < codes.size(); keycode++) {
            /* Unshifted or with Shift, in the first group */
            for (xkb_level_index_t level = 0; level < 2; level++) {
                const xkb_keysym_t *syms  = nullptr;
                const int           count = xkb_keymap_key_get_syms_by_level(keymap, keycode, 0, level, &syms);
                if (codes[keycode] && std::find(syms, syms + count, wanted) != (syms + count)) {
                    found.append(codes[keycode]);
                    break;
                }
            }
        }
#else
        Q_UNUSED(key);
#endif
        return found;
    }

    KeyFeed        feed;
    X11Keys::Codes codes {};
    /* After the feed, so it stops first */
    std::unique_ptr<X11Keys> keys;
};

}

std::unique_ptr<HostInput>
HostInput::make(const Guest &guest)
{
    return std::make_unique<UnixInput>(guest);
}
