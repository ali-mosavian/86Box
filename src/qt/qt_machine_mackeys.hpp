/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The guest's keys on macOS, read from the keyboards themselves on
 *          a thread of their own, so a busy window never holds them up.
 *          macOS lets an app read keyboards only with Input Monitoring:
 *          the first machine asks for it, and without it the window's key
 *          events send the keys as before. See qt_machine_keyfeed.hpp.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_MACHINE_MACKEYS_HPP
#define QT_MACHINE_MACKEYS_HPP

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <thread>

#include "qt_machine_keyfeed.hpp"

class MacKeys {
public:
    MacKeys(KeyFeed &feed, std::function<bool()> hasKeyboard);
    ~MacKeys();

    /* Starts reading where Input Monitoring is allowed, asking for it the
       first time; false without it */
    bool start();

    /* The virtual keys the window sends instead: Apple's ISO keyboards
       swap the two on some layouts, which only the window's keys show */
    static bool leftToWindow(uint32_t virtualKey);

    /* A key from the HID manager, on the thread */
    void hidKey(uint32_t page, uint32_t usage, bool down);

private:
    void run();

    KeyFeed              &feed;
    std::function<bool()> hasKeyboard;
    /* IOKit's HID manager */
    void             *manager = nullptr;
    std::thread       thread;
    std::atomic<bool> done { false };
    /* The keys held, so a keyboard seen twice sends each once, and the
       scan code each went to the guest as; the thread's own */
    std::array<bool, 256>     held {};
    std::array<uint16_t, 256> sentAs {};
    bool                      fn = false;
};

#endif
