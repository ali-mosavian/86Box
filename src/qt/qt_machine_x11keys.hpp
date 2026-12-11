/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The guest's keys in an X11 session, read on a thread of their
 *          own so a busy window never holds them up: XInput 2's raw key
 *          events, which come whichever window has the focus and while the
 *          machine's window grabs the keyboard, so the guest's focus
 *          decides. See qt_machine_keyfeed.hpp.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_MACHINE_X11KEYS_HPP
#define QT_MACHINE_X11KEYS_HPP

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <thread>

#include "qt_machine_keyfeed.hpp"

class X11Keys {
public:
    /* The scan code for each X key code */
    using Codes = std::array<uint16_t, 256>;

    X11Keys(KeyFeed &feed, std::function<bool()> hasKeyboard);
    ~X11Keys();

    /* Starts reading; false where the server lacks XInput 2.1 */
    bool start(const Codes &codes);

private:
    void run();

    KeyFeed              &feed;
    std::function<bool()> hasKeyboard;
    Codes                 codes {};
    /* Xlib's Display, which only the thread uses once it runs */
    void             *display = nullptr;
    int               opcode  = 0;
    std::thread       thread;
    std::atomic<bool> done { false };
};

#endif
