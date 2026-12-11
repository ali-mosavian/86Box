/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The Window and Help menus of the menu bar on macOS, for
 *          MenuRoles (qt_quick_menuroles.hpp). Qt makes the menu bar anew
 *          as a window comes to the front, and gives the system a hidden
 *          Window menu of its own unless the application already gave one.
 *          This gives the system the menus of the titles asked for as soon
 *          as the menu bar holds them, before Qt adds its own. AppKit takes
 *          a Window menu only from the menu bar in, and keeps the last one
 *          through another window's bar, where it still lists the windows
 *          in the Dock's menu. AppKit's own full-screen line is turned off.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_menuroles.hpp"
#include "qt_quick_appkit.hpp"

/* Tells its owner whenever the application's menu bar is a new one */
@interface BBMenuRolesWatch : NSObject {
@public
    MenuRoles     *owner;
    NSApplication *app;
}
@end

@implementation BBMenuRolesWatch

- (void)observeValueForKeyPath:(NSString *)keyPath
                      ofObject:(id)object
                        change:(NSDictionary<NSKeyValueChangeKey, id> *)change
                       context:(void *)context
{
    owner->apply();
}

@end

namespace {

/* The menu of a title in the menu bar, or nil */
NSMenu *
menuTitled(const QString &title)
{
    if (title.isEmpty())
        return nil;
    NSString *wanted = title.toNSString();
    for (NSMenuItem *item in NSApp.mainMenu.itemArray) {
        if (!item.hidden && item.submenu && [item.title isEqualToString:wanted])
            return item.submenu;
    }
    return nil;
}

}

void
MenuRoles::watch()
{
    /* AppKit adds an Enter Full Screen line of its own to a menu titled
       View, which already has the program's, with its keys */
    [NSUserDefaults.standardUserDefaults registerDefaults:@{@"NSFullScreenMenuItemEverywhere" : @NO}];

    /* Only AppKit's menu bar has the roles; another platform may still
       make an application later, which was not the one watched */
    if (!appKitInUse() || !NSApp)
        return;
    BBMenuRolesWatch *held = [[BBMenuRolesWatch alloc] init];
    held->owner            = this;
    held->app              = [NSApp retain];
    [held->app addObserver:held forKeyPath:@"mainMenu" options:0 context:nullptr];
    native = held;
}

void
MenuRoles::unwatch()
{
    BBMenuRolesWatch *held = static_cast<BBMenuRolesWatch *>(native);
    if (!held)
        return;
    [held->app removeObserver:held forKeyPath:@"mainMenu"];
    [held->app release];
    [held release];
    native = nullptr;
}

void
MenuRoles::apply()
{
    if (NSMenu *window = menuTitled(windowTitle))
        NSApp.windowsMenu = window;
    if (NSMenu *help = menuTitled(helpTitle))
        NSApp.helpMenu = help;
}
