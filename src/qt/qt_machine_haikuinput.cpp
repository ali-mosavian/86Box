/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The machine's input on Haiku. Qt's key events carry no key
 *          codes there, so a filter on each of the machine's windows reads
 *          the window's own key messages and sends them on as key events
 *          that do; those alone reach the guest. See
 *          qt_machine_hostinput.hpp.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_hostinput.hpp"

#include <QGuiApplication>
#include <QKeyEvent>
#include <QList>
#include <QPointer>
#include <QWindow>

#include <cstdint>
#include <unordered_map>

#include <os/AppKit.h>
#include <os/InterfaceKit.h>

#include "be_keyboard.hpp"

namespace {

/* Haiku's key code without a release of its own */
constexpr int32 pressOnly = 0x68;

/* Sends the window's key messages on to it as key events with their key
   codes, and no Qt key */
class KeyFilter final : public BMessageFilter {
public:
    explicit KeyFilter(QWindow *window)
        : BMessageFilter(B_PROGRAMMED_DELIVERY, B_ANY_SOURCE)
        , target(window)
    {
    }

    filter_result Filter(BMessage *message, BHandler **) override
    {
        const uint32 what = message->what;
        if ((what == B_KEY_DOWN) || (what == B_KEY_UP) || (what == B_UNMAPPED_KEY_DOWN) || (what == B_UNMAPPED_KEY_UP)) {
            const bool down = (what == B_KEY_DOWN) || (what == B_UNMAPPED_KEY_DOWN);
            int32      code = 0;
            message->FindInt32("key", &code);
            post(down, code);
            if ((code == pressOnly) && down)
                post(false, code);
        }
        return B_DISPATCH_MESSAGE;
    }

private:
    /* From the window's own thread; posting is safe from any */
    void post(bool down, int32 code)
    {
        QGuiApplication::postEvent(target, new QKeyEvent(down ? QEvent::KeyPress : QEvent::KeyRelease, 0, QGuiApplication::keyboardModifiers(), code, 0, 0));
    }

    QWindow *target;
};

class HaikuInput final : public HostInput {
public:
    ~HaikuInput() override
    {
        /* A window that went first took its filter with it */
        for (const Filtered &each : std::as_const(filtered)) {
            if (!each.window)
                continue;
            auto *native = reinterpret_cast<BWindow *>(each.window->winId());
            if (native->Lock()) {
                native->RemoveFilter(each.filter);
                native->Unlock();
                delete each.filter;
            }
        }
    }

    /* Only the filter's own events, with no Qt key, have the key code */
    Key key(const QKeyEvent *event) override
    {
        if (event->key() != 0)
            return {};
        const auto found = be_keycodes.find(uint8_t(event->nativeScanCode()));
        return { (found != be_keycodes.end()) ? found->second : 0u };
    }

    void watch(QWindow *window) override
    {
        for (const Filtered &each : std::as_const(filtered)) {
            if (each.window == window)
                return;
        }
        auto *filter = new KeyFilter(window);
        reinterpret_cast<BWindow *>(window->winId())->AddFilter(filter);
        filtered.append({ window, filter });
    }

private:
    struct Filtered {
        QPointer<QWindow> window;
        KeyFilter        *filter;
    };

    QList<Filtered> filtered;
};

}

std::unique_ptr<HostInput>
HostInput::make(std::function<bool()>)
{
    return std::make_unique<HaikuInput>();
}
