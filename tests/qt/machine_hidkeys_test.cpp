/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the USB HID keys the Mac key thread reads: each gives
 *          the scan code the window's key event for it gives.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include <QString>

#include "cocoa_keyboard.hpp"
#include "qt_machine_hidkeys.hpp"
#include "qt_machine_keys.hpp"

namespace {

/* The scan code a HID key gives through its virtual key code, or 0 */
uint32_t
scanCode(uint32_t usage)
{
    const int key = HidKeys::macKey(usage);
    return ((key >= 0) && (size_t(key) < cocoa_keycodes.size())) ? cocoa_keycodes[key] : 0;
}

uint16_t
usKey(char character)
{
    return keysForText(QString(QChar(character))).value(0).code;
}

}

TEST(HidKeysTest, GivesTheLettersAndDigitsOfAUsKeyboard)
{
    for (uint32_t usage = 0x04; usage <= 0x1d; usage++)
        EXPECT_EQ(scanCode(usage), usKey(char('a' + (usage - 0x04)))) << "usage " << usage;
    for (uint32_t usage = 0x1e; usage <= 0x26; usage++)
        EXPECT_EQ(scanCode(usage), usKey(char('1' + (usage - 0x1e)))) << "usage " << usage;
    EXPECT_EQ(scanCode(0x27), usKey('0'));
}

TEST(HidKeysTest, GivesTheKeysAroundTheLetters)
{
    EXPECT_EQ(scanCode(0x28), 0x1cU);  /* Return */
    EXPECT_EQ(scanCode(0x29), 0x01U);  /* Esc */
    EXPECT_EQ(scanCode(0x2a), 0x0eU);  /* Backspace */
    EXPECT_EQ(scanCode(0x35), 0x29U);  /* ` */
    EXPECT_EQ(scanCode(0x3a), 0x3bU);  /* F1 */
    EXPECT_EQ(scanCode(0x45), 0x58U);  /* F12 */
    EXPECT_EQ(scanCode(0x4a), 0x147U); /* Home */
    EXPECT_EQ(scanCode(0x52), 0x148U); /* up */
    EXPECT_EQ(scanCode(0x58), 0x11cU); /* keypad Enter */
    EXPECT_EQ(scanCode(0x62), 0x52U);  /* keypad 0 */
}

TEST(HidKeysTest, GivesTheModifiersAsTheWindowDoes)
{
    EXPECT_EQ(scanCode(0xe0), 0x1dU);  /* left Control */
    EXPECT_EQ(scanCode(0xe2), 0x38U);  /* left Option: Alt */
    EXPECT_EQ(scanCode(0xe3), 0x15bU); /* left Command: Windows */
    EXPECT_EQ(scanCode(0xe7), 0x15cU); /* right Command */
}

TEST(HidKeysTest, GivesAPcKeyboardsKeysWhereAMacHasThem)
{
    EXPECT_EQ(scanCode(0x46), 0x137U); /* Print Screen, as F13 */
    EXPECT_EQ(scanCode(0x48), 0x145U); /* Pause, as F15 */
    EXPECT_EQ(scanCode(0x49), 0x152U); /* Insert, as Help */
}

TEST(HidKeysTest, MakesKeysOthersWithFn)
{
    EXPECT_EQ(scanCode(HidKeys::withFn(0x50)), 0x147U); /* left: Home */
    EXPECT_EQ(scanCode(HidKeys::withFn(0x52)), 0x149U); /* up: Page Up */
    EXPECT_EQ(scanCode(HidKeys::withFn(0x2a)), 0x153U); /* Backspace: Delete */
    EXPECT_EQ(HidKeys::withFn(0x04), 0x04U);
}

TEST(HidKeysTest, KnowsNoKeyOutsideThePage)
{
    EXPECT_EQ(HidKeys::macKey(0x01), -1);
    EXPECT_EQ(HidKeys::macKey(0x70), -1);
    EXPECT_EQ(HidKeys::macKey(0x1000), -1);
}
