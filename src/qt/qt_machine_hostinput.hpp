/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          This computer's own side of the guest's input, one for each
 *          platform: the scan code a window key event stands for, whether
 *          a source of the platform's own sends the keys instead, who gets
 *          the desktop's shortcuts, and the wheel's units. The machine's
 *          input (EmulatorInput) asks it; each platform's file makes it.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_MACHINE_HOSTINPUT_HPP
#define QT_MACHINE_HOSTINPUT_HPP

#include <QPoint>

#include <cstdint>
#include <functional>
#include <memory>

class QKeyEvent;
class QWindow;

class HostInput {
public:
    /* What a window key event gives the guest */
    struct Key {
        /* The AT scan code, with 0x100 for an E0 one; 0 for none */
        uint32_t code = 0;
        /* Pressed and let go at once, for a key the platform reports only
           one way of */
        bool tap = false;
    };

    virtual ~HostInput() = default;

    /* This platform's. guestHasKeyboard says whether the keys are the
       guest's now: one of the machine's screens has the keyboard, in the
       window in front, and the machine takes keys. */
    static std::unique_ptr<HostInput> make(std::function<bool()> guestHasKeyboard);

    virtual Key key(const QKeyEvent *event) = 0;
    /* Whether a source of the platform's own sends the guest its keys, so
       the window's key events only drive the app's commands */
    virtual bool sendsKeys() const { return false; }
    /* Keys such as Alt+Tab go to the machine's window, or to this computer */
    virtual void takeSystemKeys(QWindow *window, bool take)
    {
        (void) window;
        (void) take;
    }
    /* A window of the machine's, whose keys the platform may need to see */
    virtual void watch(QWindow *window) { (void) window; }
    /* The wheel's turn in the emulator's units, from Qt's angleDelta */
    virtual QPoint wheel(const QPoint &angleDelta) { return angleDelta; }
};

#endif
