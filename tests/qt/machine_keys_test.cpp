/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of how host keys reach the guest's keyboard, the keys a
 *          real keyboard sends differently first, and of the keys that type
 *          a text.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include <QSet>
#include <QStringList>

#include "qt_machine_keys.hpp"

namespace {

/* Writes down what reaches the keyboard, as "down 1d", "up 137" or
   "byte e0" */
class RecordedKeyboard final : public KeyboardPort {
public:
    void input(bool down, uint16_t code) override
    {
        sent << QStringLiteral("%1 %2").arg(down ? QStringLiteral("down") : QStringLiteral("up")).arg(code, 0, 16);
    }
    void send(uint8_t byte) override { sent << QStringLiteral("byte %1").arg(byte, 0, 16); }
    bool held(uint16_t code) const override { return holding.contains(code); }

    QStringList    sent;
    QSet<uint16_t> holding;
};

QStringList
press(uint32_t code, const KeyRules &rules = {}, const QSet<uint16_t> &holding = {})
{
    RecordedKeyboard keyboard;
    keyboard.holding = holding;
    sendKey(keyboard, true, code, rules);
    sendKey(keyboard, false, code, rules);
    return keyboard.sent;
}

}

TEST(GuestKeys, SendsAnOrdinaryKeyAsItIs)
{
    EXPECT_EQ(press(0x1e), QStringList({ "down 1e", "up 1e" }));
}

TEST(GuestKeys, PutsAFakeShiftAroundPrintScreen)
{
    EXPECT_EQ(press(0x137), QStringList({ "down 12a", "down 137", "up 137", "up 12a" }));
}

TEST(GuestKeys, SendsSysRqForPrintScreenWithAlt)
{
    EXPECT_EQ(press(0x137, {}, { 0x38 }), QStringList({ "down 54", "up 54" }));
    EXPECT_EQ(press(0x137, {}, { 0x138 }), QStringList({ "down 54", "up 54" }));
}

TEST(GuestKeys, SendsAltWithAHostSysRq)
{
    EXPECT_EQ(press(0x54), QStringList({ "down 38", "down 54", "up 54", "up 38" }));
}

TEST(GuestKeys, StartsPauseWithE1)
{
    EXPECT_EQ(press(0x145), QStringList({ "down e11d", "down 45", "up e11d", "up 45" }));
}

TEST(GuestKeys, SendsBreakForPauseWithCtrl)
{
    EXPECT_EQ(press(0x145, {}, { 0x1d }), QStringList({ "down 146", "up 146" }));
    EXPECT_EQ(press(0x145, {}, { 0x11d }), QStringList({ "down 146", "up 146" }));
}

TEST(GuestKeys, MakesRightCtrlLeftAltWhenAsked)
{
    EXPECT_EQ(press(0x11d), QStringList({ "down 11d", "up 11d" }));

    KeyRules rules;
    rules.rightCtrlIsLeftAlt = true;
    EXPECT_EQ(press(0x11d, rules), QStringList({ "down 38", "up 38" }));
}

TEST(GuestKeys, SendsABreakCodeMakeAsBytesOnThePressOnly)
{
    EXPECT_EQ(press(0xaa), QStringList({ "byte aa" }));
    EXPECT_EQ(press(0x10b), QStringList({ "byte e0", "byte b" }));
    EXPECT_EQ(press(0x1c5), QStringList({ "byte e0", "byte c5" }));
}

TEST(GuestKeys, HoldsBackABreakCodeMakeWhenNotAllowed)
{
    KeyRules rules;
    rules.breakCodesAllowed = false;
    EXPECT_TRUE(press(0xaa, rules).isEmpty());
}

TEST(GuestKeys, PassesEveryKeyThroughForTheMachinesOwnKeyboard)
{
    KeyRules rules;
    rules.passThrough = true;
    EXPECT_EQ(press(0x137, rules), QStringList({ "down 137", "up 137" }));
    EXPECT_EQ(press(0x145, rules, { 0x1d }), QStringList({ "down 145", "up 145" }));
    EXPECT_EQ(press(0xaa, rules), QStringList({ "down aa", "up aa" }));
}

TEST(TypedText, TypesLettersDigitsAndSignsWithShiftWhereNeeded)
{
    const QList<TypedKey> keys     = keysForText(QStringLiteral("aZ1!~"));
    const QList<TypedKey> expected = {
        { 0x1e, false },
        { 0x2c, true  },
        { 0x02, false },
        { 0x02, true  },
        { 0x29, true  }
    };
    EXPECT_EQ(keys, expected);
}

TEST(TypedText, TypesEachLineEndAsOneEnter)
{
    const QList<TypedKey> enter = {
        { 0x1c, false }
    };
    EXPECT_EQ(keysForText(QStringLiteral("\r\n")), enter);
    EXPECT_EQ(keysForText(QStringLiteral("\n")), enter);
    EXPECT_EQ(keysForText(QStringLiteral("\r")), enter);
    EXPECT_EQ(keysForText(QStringLiteral("\t")), QList<TypedKey>({
                                                     { 0x0f, false }
    }));
}

TEST(TypedText, LeavesOutWhatAUsKeyboardCannotType)
{
    EXPECT_EQ(keysForText(QStringLiteral("é€")), QList<TypedKey>());
    EXPECT_EQ(keysForText(QStringLiteral("aéb")), QList<TypedKey>({
                                                      { 0x1e, false },
                                                      { 0x30, false }
    }));
}

TEST(TypedText, CoversEveryPrintableCharacter)
{
    for (char16_t c = u' '; c <= u'~'; ++c)
        EXPECT_EQ(keysForText(QString(QChar(c))).size(), 1) << char(c);
}
