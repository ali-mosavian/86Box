/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the keys a keyboard source's own thread gives the
 *          guest: the window's commands kept from it, and the repeats of
 *          a held key.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "qt_machine_keyfeed.hpp"
#include "recorded_keyboard.hpp"

namespace {

constexpr uint16_t leftCtrl  = 0x1d;
constexpr uint16_t leftAlt   = 0x38;
constexpr uint16_t leftShift = 0x2a;
constexpr uint16_t command   = 0x15b;
constexpr uint16_t keyA      = 0x1e;
constexpr uint16_t keyM      = 0x32;
constexpr uint16_t end       = 0x14f;

KeyCommands
commandsFor(const QStringList &keys, Host::System system = Host::System::Other, const KeyCodes &codes = {})
{
    QList<QKeySequence> sequences;
    for (const QString &text : keys)
        sequences.append(QKeySequence(text, QKeySequence::PortableText));
    return KeyCommands(sequences, codes, system);
}

/* A feed to a recorded keyboard, with the commands given */
struct Feed {
    explicit Feed(const QStringList &keys = {}, Host::System system = Host::System::Other)
        : feed(keyboard, [] { return KeyRules(); }, system)
    {
        feed.setCommands(commandsFor(keys, system));
        feed.setRepeat(500, 30);
    }

    RecordedKeyboard keyboard;
    KeyFeed          feed;
};

}

TEST(KeyCommandsTest, FindsAKeyEveryLayoutHasInOnePlace)
{
    const KeyCommands commands = commandsFor({ "Ctrl+Alt+Home" });
    EXPECT_TRUE(commands.gives(Qt::ControlModifier | Qt::AltModifier, 0x147));
    EXPECT_FALSE(commands.gives(Qt::ControlModifier, 0x147));
    EXPECT_FALSE(commands.gives(Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier, 0x147));
}

TEST(KeyCommandsTest, FindsACharacterOnTheLayoutsKey)
{
    /* M on an AZERTY keyboard is where a US one has the semicolon */
    const KeyCommands commands = commandsFor({ "Ctrl+Alt+M" }, Host::System::Other,
                                             [](Qt::Key key) { return key == Qt::Key_M ? QList<uint16_t> { 0x27 } : QList<uint16_t> {}; });
    EXPECT_TRUE(commands.gives(Qt::ControlModifier | Qt::AltModifier, 0x27));
    EXPECT_FALSE(commands.gives(Qt::ControlModifier | Qt::AltModifier, keyM));
}

TEST(KeyCommandsTest, FallsBackToTheUsKeyboard)
{
    EXPECT_TRUE(commandsFor({ "Ctrl+Alt+M" }).gives(Qt::ControlModifier | Qt::AltModifier, keyM));
}

TEST(KeyCommandsTest, TakesTheKeypadsDigitsToo)
{
    const KeyCommands commands = commandsFor({ "Ctrl+1" });
    EXPECT_TRUE(commands.gives(Qt::ControlModifier, 0x02));
    EXPECT_TRUE(commands.gives(Qt::ControlModifier, 0x4f));
}

TEST(KeyCommandsTest, NamesTheMacsCommandKeyCtrl)
{
    EXPECT_EQ(KeyCommands::modifiers({ command }, Host::System::MacOS), Qt::ControlModifier);
    EXPECT_EQ(KeyCommands::modifiers({ leftCtrl }, Host::System::MacOS), Qt::MetaModifier);
    EXPECT_EQ(KeyCommands::modifiers({ command }, Host::System::Other), Qt::MetaModifier);
    EXPECT_EQ(KeyCommands::modifiers({ leftCtrl, leftShift }, Host::System::Other), Qt::ControlModifier | Qt::ShiftModifier);
}

TEST(KeyRepeatTest, RepeatsTheHeldKeyAfterTheDelay)
{
    KeyRepeat repeat;
    repeat.setRate(500, 30);
    repeat.pressed(keyA, 0);
    EXPECT_EQ(repeat.wait(0), 500);
    EXPECT_EQ(repeat.take(499), 0);
    EXPECT_EQ(repeat.take(500), keyA);
    EXPECT_EQ(repeat.wait(500), 30);
    EXPECT_EQ(repeat.take(530), keyA);
}

TEST(KeyRepeatTest, StartsOverAfterAHoldUp)
{
    KeyRepeat repeat;
    repeat.setRate(500, 30);
    repeat.pressed(keyA, 0);
    EXPECT_EQ(repeat.take(2000), keyA);
    EXPECT_EQ(repeat.take(2001), 0);
    EXPECT_EQ(repeat.wait(2000), 30);
}

TEST(KeyRepeatTest, KeepsRepeatingWhenAModifierGoesDown)
{
    KeyRepeat repeat;
    repeat.setRate(500, 30);
    repeat.pressed(keyA, 0);
    repeat.pressed(leftShift, 100);
    EXPECT_EQ(repeat.take(500), keyA);
    repeat.released(keyA);
    EXPECT_EQ(repeat.wait(600), -1);
}

TEST(KeyFeedTest, SendsKeysAsTheyCome)
{
    Feed f;
    f.feed.key(true, keyA, true, 0);
    f.feed.key(false, keyA, true, 10);
    EXPECT_EQ(f.keyboard.sent, QStringList({ "down 1e", "up 1e" }));
}

TEST(KeyFeedTest, KeepsACommandsKeyFromTheGuest)
{
    Feed f({ "Ctrl+End" });
    f.feed.key(true, leftCtrl, true, 0);
    f.feed.key(true, end, true, 10);
    f.feed.key(false, end, true, 20);
    f.feed.key(false, leftCtrl, true, 30);
    EXPECT_EQ(f.keyboard.sent, QStringList({ "down 1d", "up 1d" }));
}

TEST(KeyFeedTest, MatchesTheMacsCommandKeyAsCtrl)
{
    Feed f({ "Ctrl+Alt+M" }, Host::System::MacOS);
    f.feed.key(true, command, true, 0);
    f.feed.key(true, leftAlt, true, 0);
    f.feed.key(true, keyM, true, 0);
    EXPECT_EQ(f.keyboard.sent, QStringList({ "down 15b", "down 38" }));
}

TEST(KeyFeedTest, SendsNothingTypedElsewhere)
{
    /* X11's raw keys and the Mac's keyboards come for every app */
    Feed f;
    f.feed.key(true, keyA, false, 0);
    f.feed.key(false, keyA, false, 10);
    f.feed.key(true, keyA, false, 20);
    f.feed.key(true, keyA, true, 30);
    EXPECT_TRUE(f.keyboard.sent.isEmpty());
}

TEST(KeyFeedTest, ReleasesAKeyThatLeftWithTheKeyboard)
{
    Feed f;
    f.feed.key(true, keyA, true, 0);
    f.feed.key(false, keyA, false, 10);
    EXPECT_EQ(f.keyboard.sent, QStringList({ "down 1e", "up 1e" }));
}

TEST(KeyFeedTest, RepeatsAHeldKey)
{
    Feed f;
    f.feed.key(true, keyA, true, 0);
    EXPECT_EQ(f.feed.tick(true, 100), 400);
    EXPECT_EQ(f.feed.tick(true, 500), 30);
    EXPECT_EQ(f.keyboard.sent, QStringList({ "down 1e", "down 1e" }));
}

TEST(KeyFeedTest, StopsRepeatingWithoutTheKeyboard)
{
    Feed f;
    f.feed.key(true, keyA, true, 0);
    EXPECT_EQ(f.feed.tick(false, 500), -1);
    EXPECT_EQ(f.feed.tick(true, 600), -1);
    EXPECT_EQ(f.keyboard.sent, QStringList({ "down 1e" }));
}

TEST(KeyFeedTest, LeavesRepeatsToASourceThatSendsThem)
{
    Feed f;
    f.feed.key(true, keyA, true, 0);
    f.feed.key(true, keyA, true, 500);
    EXPECT_EQ(f.feed.tick(true, 600), -1);
    f.feed.key(false, keyA, true, 700);
    f.feed.key(true, keyA, true, 800);
    EXPECT_EQ(f.feed.tick(true, 2000), -1);
    EXPECT_EQ(f.keyboard.sent, QStringList({ "down 1e", "down 1e", "up 1e", "down 1e" }));
}
