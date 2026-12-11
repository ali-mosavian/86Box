/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of MenuRoles on macOS: the system gets the menu bar's
 *          Window and Help menus by their titles as the bar comes in, and
 *          keeps a Window menu still in the bar, such as Qt's own, where
 *          the bar has none of those titles; and AppKit adds no full-screen
 *          line of its own. Menu bars are set directly; nothing is shown.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "qt_quick_menuroles.hpp"

#include <QGuiApplication>

#import <AppKit/AppKit.h>

namespace {

/* A menu bar with a menu of each title. Each holds a line: AppKit reads a
   Window menu's last line as it takes it. */
NSMenu *
barOf(NSArray<NSString *> *titles)
{
    NSMenu *bar = [[[NSMenu alloc] initWithTitle:@""] autorelease];
    for (NSString *title in titles) {
        NSMenuItem *item = [[[NSMenuItem alloc] initWithTitle:title action:nil keyEquivalent:@""] autorelease];
        item.submenu     = [[[NSMenu alloc] initWithTitle:title] autorelease];
        [item.submenu addItemWithTitle:@"Minimize" action:nil keyEquivalent:@""];
        [bar addItem:item];
    }
    return bar;
}

NSMenu *
menuOf(NSMenu *bar, NSString *title)
{
    return [bar itemWithTitle:title].submenu;
}

class MenuRolesTest : public ::testing::Test {
protected:
    void SetUp() override
    {
        NSApp.windowsMenu = nil;
        NSApp.helpMenu    = nil;
        roles.setWindowMenu(QStringLiteral("Window"));
        roles.setHelpMenu(QStringLiteral("Help"));
    }

    MenuRoles roles;
};

}

TEST_F(MenuRolesTest, GivesTheSystemTheBarsWindowAndHelpMenus)
{
    NSMenu *bar    = barOf(@[ @"Machine", @"Window", @"Help" ]);
    NSApp.mainMenu = bar;
    EXPECT_EQ(NSApp.windowsMenu, menuOf(bar, @"Window"));
    EXPECT_EQ(NSApp.helpMenu, menuOf(bar, @"Help"));
}

/* Each machine window has a bar of its own, which the system gets as that
   window comes to the front */
TEST_F(MenuRolesTest, EachMachinesBarGivesItsOwn)
{
    NSApp.mainMenu = barOf(@[ @"Machine", @"Window", @"Help" ]);
    NSMenu *other  = barOf(@[ @"Machine", @"Window", @"Help" ]);
    NSApp.mainMenu = other;
    EXPECT_EQ(NSApp.windowsMenu, menuOf(other, @"Window"));
    EXPECT_EQ(NSApp.helpMenu, menuOf(other, @"Help"));
}

/* A Window menu that is in the bar, such as Qt's own, stays */
TEST_F(MenuRolesTest, KeepsAWindowMenuStillInTheBar)
{
    NSMenu *bar       = barOf(@[ @"Library", @"QtWindowMenu" ]);
    NSApp.mainMenu    = bar;
    NSApp.windowsMenu = menuOf(bar, @"QtWindowMenu");
    roles.apply();
    EXPECT_EQ(NSApp.windowsMenu, menuOf(bar, @"QtWindowMenu"));
}

TEST_F(MenuRolesTest, StopsWhenGone)
{
    {
        MenuRoles gone;
        gone.setWindowMenu(QStringLiteral("Screens"));
    }
    NSMenu *bar    = barOf(@[ @"Screens", @"Window" ]);
    NSApp.mainMenu = bar;
    EXPECT_EQ(NSApp.windowsMenu, menuOf(bar, @"Window"));
}

/* AppKit adds an Enter Full Screen line of its own to a menu titled View,
   where the program's View menu has its own: the system adds none */
TEST_F(MenuRolesTest, LeavesTheFullScreenLineToTheProgram)
{
    EXPECT_TRUE([[NSUserDefaults.standardUserDefaults objectForKey:@"NSFullScreenMenuItemEverywhere"] isEqual:@NO]);
}

int
main(int argc, char **argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    QGuiApplication app(argc, argv);
    // No Dock icon or menu bar while it runs: nothing of it is seen
    [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
    return RUN_ALL_TESTS();
}
