/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the keys of the app's commands while a machine runs:
 *          which command a key press gives, and how the keys are shown.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include <QKeyEvent>

#include "qt_machine_shortcuts.hpp"

namespace {

QKeyEvent
keyPress(int key, Qt::KeyboardModifiers modifiers)
{
    return QKeyEvent(QEvent::KeyPress, key, modifiers);
}

MachineShortcuts
table()
{
    return MachineShortcuts({
        { QStringLiteral("pause"),      QStringLiteral("Ctrl+Shift+P")  },
        { QStringLiteral("fullscreen"), QStringLiteral("Ctrl+Alt+PgUp") },
        { QStringLiteral("zoom"),       QStringLiteral("Ctrl++")        },
        { QStringLiteral("nmi"),        QString()                       },
    });
}

}

TEST(MachineShortcuts, GivesTheCommandOfItsKeys)
{
    const MachineShortcuts shortcuts = table();
    const QKeyEvent        pause     = keyPress(Qt::Key_P, Qt::ControlModifier | Qt::ShiftModifier);
    const QKeyEvent        full      = keyPress(Qt::Key_PageUp, Qt::ControlModifier | Qt::AltModifier);
    const QKeyEvent        other     = keyPress(Qt::Key_P, Qt::ControlModifier);

    EXPECT_EQ(shortcuts.command(&pause), QStringLiteral("pause"));
    EXPECT_EQ(shortcuts.command(&full), QStringLiteral("fullscreen"));
    EXPECT_TRUE(shortcuts.command(&other).isEmpty());
    EXPECT_TRUE(shortcuts.gives(&pause, QStringLiteral("pause")));
    EXPECT_FALSE(shortcuts.gives(&pause, QStringLiteral("fullscreen")));
}

TEST(MachineShortcuts, MatchesTheKeypadsKeysToo)
{
    const MachineShortcuts shortcuts = table();
    const QKeyEvent        plus      = keyPress(Qt::Key_Plus, Qt::ControlModifier | Qt::KeypadModifier);

    EXPECT_EQ(shortcuts.command(&plus), QStringLiteral("zoom"));
}

TEST(MachineShortcuts, NeverMatchesAKeyEventWithoutAKey)
{
    const MachineShortcuts shortcuts = table();
    const QKeyEvent        none      = keyPress(0, Qt::NoModifier);

    EXPECT_TRUE(shortcuts.command(&none).isEmpty());
    EXPECT_FALSE(shortcuts.gives(&none, QStringLiteral("nmi")));
}

/* The main Enter key is Enter on a PC's keyboard, as on the keypad, not
   Qt's "Return" */
TEST(MachineShortcuts, CallsTheEnterKeyEnter)
{
    EXPECT_EQ(MachineShortcuts::text(QKeySequence(QStringLiteral("Ctrl+Alt+Return"))), QStringLiteral("Ctrl Alt Enter"));
    EXPECT_EQ(MachineShortcuts::text(QKeySequence(QStringLiteral("Ctrl+Enter"))), QStringLiteral("Ctrl Enter"));
}

TEST(MachineShortcuts, ShowsKeysApartAndLeavesOutCommandsWithout)
{
    const QVariantMap shown = table().shown();

    EXPECT_EQ(shown.value(QStringLiteral("pause")).toString(), QStringLiteral("Ctrl Shift P"));
    EXPECT_EQ(shown.value(QStringLiteral("fullscreen")).toString(), QStringLiteral("Ctrl Alt PgUp"));
    EXPECT_EQ(shown.value(QStringLiteral("zoom")).toString(), QStringLiteral("Ctrl +"));
    EXPECT_FALSE(shown.contains(QStringLiteral("nmi")));
    EXPECT_EQ(table().shown(QStringLiteral("pause")), QStringLiteral("Ctrl Shift P"));
}
