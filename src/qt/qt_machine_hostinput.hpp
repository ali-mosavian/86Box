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
 *          a source of the platform's own sends the keys instead, from a
 *          thread of its own, who gets the desktop's shortcuts, and the
 *          wheel's units. The machine's input (EmulatorInput) asks it;
 *          each platform's file makes it.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_MACHINE_HOSTINPUT_HPP
#define QT_MACHINE_HOSTINPUT_HPP

#include <QKeySequence>
#include <QList>
#include <QPoint>

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>

#include "qt_machine_keys.hpp"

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

    /* The guest's side, for a source that sends keys itself */
    struct Guest {
        /* Whether the keys are the guest's now: one of the machine's
           screens has the keyboard, in the window in front, and the machine
           takes keys. Any thread may ask. */
        std::function<bool()> hasKeyboard;
        /* The guest's keyboard and how keys reach it */
        KeyboardPort             *keyboard = nullptr;
        std::function<KeyRules()> rules;
    };

    virtual ~HostInput() = default;

    /* This platform's */
    static std::unique_ptr<HostInput> make(const Guest &guest);
    /* Held while keys go to the emulator, so they go from one thread at a
       time */
    static std::mutex &keyLock();

    virtual Key key(const QKeyEvent *event) = 0;
    /* Whether a source of the platform's own sent the guest this key, so
       the window's key event only drives the app's commands */
    virtual bool sendsKey(const QKeyEvent *event) const
    {
        (void) event;
        return false;
    }
    /* The window's commands, which a source of the platform's own keeps
       from the guest; again when the machine's screen gets the keyboard,
       as the layout may have changed */
    virtual void setCommands(const QList<QKeySequence> &commands) { (void) commands; }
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
