/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          AppFront on macOS: Beigebox's processes share one bundle, so a
 *          process lets that bundle's apps in, the others with it, and the
 *          one asked activates. Before macOS 14 an app comes forward when
 *          it asks.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_appfront.hpp"

#import <AppKit/AppKit.h>

void
AppFront::letOthersIn()
{
#if __MAC_OS_X_VERSION_MAX_ALLOWED >= 140000
    if (@available(macOS 14, *)) {
        if (NSString *ours = NSBundle.mainBundle.bundleIdentifier)
            [NSApp yieldActivationToApplicationWithBundleIdentifier:ours];
    }
#endif
}

void
AppFront::take()
{
#if __MAC_OS_X_VERSION_MAX_ALLOWED >= 140000
    if (@available(macOS 14, *)) {
        [NSApp activate];
        return;
    }
#endif
    [NSApp activateIgnoringOtherApps:YES];
}
