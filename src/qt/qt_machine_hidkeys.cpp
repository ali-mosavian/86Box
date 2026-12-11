/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          USB HID keyboard keys as macOS names them; see
 *          qt_machine_hidkeys.hpp. Usages from the USB HID Usage Tables,
 *          Keyboard/Keypad page; virtual key codes from Apple's
 *          HIToolbox Events.h.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_hidkeys.hpp"

namespace HidKeys {

namespace {

// clang-format off
/* Usages 0x04 to 0x73, in order: letters, digits, the main block, F1 to
   F12, the editing keys and the keypad, the ISO key and F13 to F24 */
constexpr int16_t mainKeys[] = {
    0x00, 0x0b, 0x08, 0x02, 0x0e, 0x03, 0x05, 0x04, /* a b c d e f g h */
    0x22, 0x26, 0x28, 0x25, 0x2e, 0x2d, 0x1f, 0x23, /* i j k l m n o p */
    0x0c, 0x0f, 0x01, 0x11, 0x20, 0x09, 0x0d, 0x07, /* q r s t u v w x */
    0x10, 0x06,                                     /* y z */
    0x12, 0x13, 0x14, 0x15, 0x17, 0x16, 0x1a, 0x1c, /* 1 2 3 4 5 6 7 8 */
    0x19, 0x1d,                                     /* 9 0 */
    0x24, 0x35, 0x33, 0x30, 0x31, 0x1b, 0x18, 0x21, /* Return Esc Backspace Tab Space - = [ */
    0x1e, 0x2a, 0x2a, 0x29, 0x27, 0x32, 0x2b, 0x2f, /* ] \ non-US # ; ' ` , . */
    0x2c, 0x39,                                     /* / Caps Lock */
    0x7a, 0x78, 0x63, 0x76, 0x60, 0x61, 0x62, 0x64, /* F1 to F8 */
    0x65, 0x6d, 0x67, 0x6f,                         /* F9 to F12 */
    0x69, 0x6b, 0x71,                               /* Print Screen, Scroll Lock, Pause: F13 to F15 */
    0x72, 0x73, 0x74, 0x75, 0x77, 0x79,             /* Insert (Help) Home PageUp Delete End PageDown */
    0x7c, 0x7b, 0x7d, 0x7e,                         /* right left down up */
    0x47, 0x4b, 0x43, 0x4e, 0x45, 0x4c,             /* keypad: Num Lock (Clear) / * - + Enter */
    0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5b, /* keypad 1 to 8 */
    0x5c, 0x52, 0x41,                               /* keypad 9 0 . */
    0x0a, 0x6e, -1,   0x51,                         /* non-US \ (ISO section), Application, Power, keypad = */
    0x69, 0x6b, 0x71, 0x6a, 0x40, 0x4f, 0x50, 0x5a, /* F13 to F20 */
    -1,   -1,   -1,   -1,                           /* F21 to F24 */
};
// clang-format on

struct Usage {
    uint32_t usage;
    int      key;
};

constexpr Usage others[] = {
    { 0x75, 0x72 }, /* Help */
    { 0x7f, 0x4a }, /* Mute */
    { 0x80, 0x48 }, /* Volume up */
    { 0x81, 0x49 }, /* Volume down */
    { 0x85, 0x5f }, /* keypad comma: JIS keypad comma */
    { 0x87, 0x5e }, /* International 1: JIS underscore (Ro) */
    { 0x89, 0x5d }, /* International 3: JIS yen */
    { 0x90, 0x68 }, /* LANG1: JIS kana */
    { 0x91, 0x66 }, /* LANG2: JIS eisu */
    { 0xe0, 0x3b }, /* left Control */
    { 0xe1, 0x38 }, /* left Shift */
    { 0xe2, 0x3a }, /* left Option */
    { 0xe3, 0x37 }, /* left Command */
    { 0xe4, 0x3e }, /* right Control */
    { 0xe5, 0x3c }, /* right Shift */
    { 0xe6, 0x3d }, /* right Option */
    { 0xe7, 0x36 }, /* right Command */
};

constexpr uint32_t firstMain = 0x04;

}

int
macKey(uint32_t usage)
{
    if ((usage >= firstMain) && (usage < firstMain + sizeof(mainKeys) / sizeof(mainKeys[0])))
        return mainKeys[usage - firstMain];
    for (const Usage &other : others) {
        if (other.usage == usage)
            return other.key;
    }
    return -1;
}

uint32_t
withFn(uint32_t usage)
{
    switch (usage) {
        case 0x2a: /* Backspace: forward Delete */
            return 0x4c;
        case 0x28: /* Return: keypad Enter */
            return 0x58;
        case 0x50: /* left: Home */
            return 0x4a;
        case 0x4f: /* right: End */
            return 0x4d;
        case 0x52: /* up: Page Up */
            return 0x4b;
        case 0x51: /* down: Page Down */
            return 0x4e;
        default:
            return usage;
    }
}

}
