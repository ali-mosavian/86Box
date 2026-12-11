/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The machine's input on macOS: keys from the keyboards on a
 *          thread of their own where Input Monitoring is allowed
 *          (qt_machine_mackeys.hpp), else by the window's virtual key codes
 *          and the native modifier flags; the wheel in whole
 *          notches, and a captured mouse held still while the Cocoa event
 *          filter (macos_event_filter.mm) reads its movement and buttons.
 *          See qt_machine_hostinput.hpp and qt_machine_pointer.hpp.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_hostinput.hpp"
#include "qt_machine_pointer.hpp"

#include <QKeyEvent>
#include <QWindow>

#include <cstdint>
#include <memory>
#include <utility>

#include <CoreGraphics/CoreGraphics.h>

#include "cocoa_keyboard.hpp"
#include "qt_machine_keyfeed.hpp"
#include "qt_machine_mackeys.hpp"
// The namespace avoids clashing typedefs; the header is here for its
// #defines alone
namespace IOKit {
#include <IOKit/hidsystem/IOLLEvent.h>
}

namespace {

/* AppKit's, here because C++ can't import AppKit
   https://developer.apple.com/documentation/appkit/nseventmodifierflags/ */
constexpr qint32 NSEventModifierFlagCommand = 1 << 20;

/* Listed as device-dependent in IOLLEvent.h, but the only way to tell left
   and right modifiers apart with Qt 6 on macOS */
constexpr std::pair<uint32_t, uint16_t> modifierKeys[] = {
    { NX_DEVICELCTLKEYMASK,                0x1d  },
    { NX_DEVICELSHIFTKEYMASK,              0x2a  },
    { NX_DEVICERSHIFTKEYMASK,              0x36  },
    { NX_DEVICELCMDKEYMASK,                0x15b },
    { NX_DEVICERCMDKEYMASK,                0x15c },
    { NX_DEVICELALTKEYMASK,                0x38  },
    { NX_DEVICERALTKEYMASK,                0x138 },
    { NX_DEVICE_ALPHASHIFT_STATELESS_MASK, 0x3a  },
    { NX_DEVICERCTLKEYMASK,                0x11d },
};

constexpr uint32_t isoSection = 0x0a;
constexpr uint32_t ansiGrave  = 0x32;

bool
isModifier(int key)
{
    return (key == Qt::Key_Shift) || (key == Qt::Key_Control) || (key == Qt::Key_Meta) || (key == Qt::Key_Alt) || (key == Qt::Key_AltGr)
        || (key == Qt::Key_CapsLock);
}

/* What the key types on a layout whose ISO_Section and ANSI_Grave keys
   come swapped: the system reports one for the other */
bool
showsSwap(uint32_t virtualKey, int key)
{
    if (virtualKey == ansiGrave)
        /* Croatian, French, German, Icelandic, Italian, Norwegian,
           Portuguese, Spanish, Spanish Latin America, Turkish Q; French
           Canadian; Romanian; Hungarian; Russian upper two levels; Turkish F */
        return (key == Qt::Key_Less) || (key == Qt::Key_Greater) || (key == Qt::Key_Ugrave) || (key == Qt::Key_Icircumflex)
            || (key == Qt::Key_Iacute) || (key == Qt::Key_BracketLeft) || (key == Qt::Key_BracketRight) || (key == Qt::Key_W);
    /* Arabic, British, Bulgarian, Danish, Dutch, Greek, Hebrew, Hungarian,
       International English, Norwegian, Portuguese, Russian, Swiss,
       Swedish, Turkish F; Belgian, French; Brazilian; Croatian; Danish;
       German (0x1ffffff from one tester), Polish; Icelandic; Spanish;
       Turkish Q; French Canadian, Ukrainian */
    return (key == Qt::Key_paragraph) || (key == Qt::Key_plusminus) || (key == Qt::Key_At) || (key == Qt::Key_NumberSign)
        || (key == Qt::Key_Apostrophe) || (key == Qt::Key_QuoteDbl) || (key == Qt::Key_QuoteLeft) || (key == Qt::Key_Dollar)
        || (key == Qt::Key_AsciiCircum) || (key == 0x1ffffff) || (key == Qt::Key_degree) || (key == Qt::Key_0) || (key == Qt::Key_diaeresis)
        || (key == Qt::Key_acute) || (key == Qt::Key_Asterisk) || (key == Qt::Key_masculine) || (key == Qt::Key_ordfeminine)
        || (key == Qt::Key_Eacute) || (key == Qt::Key_Slash);
}

class MacInput final : public HostInput {
public:
    explicit MacInput(const Guest &guest)
        : feed(*guest.keyboard, guest.rules)
        , keys(std::make_unique<MacKeys>(feed, guest.hasKeyboard))
    {
        if (!keys->start())
            keys.reset();
    }

    bool sendsKey(const QKeyEvent *event) const override
    {
        if (!keys)
            return false;
        /* A modifier's own events have no virtual key, as below */
        if ((event->nativeVirtualKey() == 0) && isModifier(event->key()))
            return true;
        return !MacKeys::leftToWindow(event->nativeVirtualKey());
    }

    void setCommands(const QList<QKeySequence> &commands) override
    {
        /* Command keys typed by character match a US layout's keys */
        if (keys)
            feed.setCommands(KeyCommands(commands, {}));
    }

    Key key(const QKeyEvent *event) override
    {
        /* A modifier's own events have no virtual key (QTBUG-69608): the
           native modifier flags tell which one changed, one at a time */
        if ((event->nativeVirtualKey() == 0) && isModifier(event->key())) {
            const uint32_t changed = lastModifiers ^ event->nativeModifiers();
            for (const auto &[mask, code] : modifierKeys) {
                if (changed & mask) {
                    lastModifiers ^= mask;
                    return { code };
                }
            }
            /* Caps Lock comes as a press when it turns on and a release
               when it turns off, so it can't be held: a tap each time */
            if (event->key() == Qt::Key_CapsLock)
                return { 0x3a, true };
            return {};
        }

        /* Apple ISO keyboards swap ISO_Section and ANSI_Grave on some
           layouts and models; the layout's mapping tells which */
        uint32_t virtualKey = event->nativeVirtualKey();
        if ((virtualKey == isoSection) || (virtualKey == ansiGrave)) {
            if (showsSwap(virtualKey, event->key()))
                isoSwap = true;
            if (isoSwap)
                virtualKey = (virtualKey == isoSection) ? ansiGrave : isoSection;
        }
        /* Command with forward Delete is Insert */
        if ((event->nativeModifiers() & NSEventModifierFlagCommand)
            && ((event->nativeVirtualKey() == uint32_t(nvk_Delete)) || (event->key() == Qt::Key_Delete)))
            virtualKey = nvk_Insert;

        return { (virtualKey < cocoa_keycodes.size()) ? cocoa_keycodes[virtualKey] : 0 };
    }

    /* The emulator counts the wheel in notches here; Qt in eighths of a
       degree, 120 to a notch */
    QPoint wheel(const QPoint &angleDelta) override
    {
        wheelLeft += angleDelta;
        const QPoint notches(wheelLeft.x() / 120, wheelLeft.y() / 120);
        wheelLeft -= notches * 120;
        return notches;
    }

private:
    uint32_t lastModifiers = 0;
    bool     isoSwap       = false;
    QPoint   wheelLeft;
    KeyFeed  feed;
    /* After the feed, so it stops first */
    std::unique_ptr<MacKeys> keys;
};

/* The pointer stays where it is while the Cocoa event filter reads the
   movement, the buttons and the wheel */
class CocoaGrab final : public PointerGrab {
public:
    void capture(QWindow *, const QRect &) override { CGAssociateMouseAndMouseCursorPosition(false); }
    void release() override { CGAssociateMouseAndMouseCursorPosition(true); }
    bool moved(QWindow *, const QRect &, const QPoint &) override { return true; }
    void left(QWindow *, const QRect &) override { }
    bool takesButtons() const override { return true; }
};

}

std::unique_ptr<HostInput>
HostInput::make(const Guest &guest)
{
    return std::make_unique<MacInput>(guest);
}

std::unique_ptr<PointerGrab>
makeCocoaGrab()
{
    return std::make_unique<CocoaGrab>();
}
