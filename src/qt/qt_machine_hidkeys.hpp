/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          USB HID keyboard keys as macOS names them, for the keys the Mac
 *          key thread reads from the keyboard itself; the virtual key code
 *          then gives the scan code as for the window's keys
 *          (cocoa_keyboard.hpp). Fn on Apple's keyboards makes some keys
 *          others, as macOS does.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_MACHINE_HIDKEYS_HPP
#define QT_MACHINE_HIDKEYS_HPP

#include <cstdint>

namespace HidKeys {

/* Apple's Fn key, on its own page */
constexpr uint32_t appleTopCasePage  = 0x00ff;
constexpr uint32_t appleKeyboardPage = 0xff01;
constexpr uint32_t appleFn           = 0x03;

/* The macOS virtual key code of a key on the keyboard page, or -1 */
int macKey(uint32_t usage);
/* The key a key is with Fn held: Home for the left arrow, as macOS has it */
uint32_t withFn(uint32_t usage);

}

#endif
