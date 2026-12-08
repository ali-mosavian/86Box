/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The green title-bar button of a window on macOS, for
 *          FrameFullScreen (qt_quick_framefullscreen.hpp): it stays on,
 *          though Qt turns it off whenever the window's size limits make
 *          its size fixed, and does the system's own full screen. As the
 *          system begins full screen, by the button or any other way, the
 *          window is told before it grows. In full screen the menu bar and
 *          the title bar drop in over the window's top, under a camera
 *          housing only the title bar: how far they come is measured here.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_framefullscreen.hpp"
#include "qt_quick_appkit.hpp"

#include <algorithm>

/* Keeps the button on and listens for the window going full screen */
@interface BBFrameFullScreenWatch : NSObject {
@public
    FrameFullScreen *owner;
    NSButton        *button;
    NSWindow        *window;
    BOOL             turningOn;
}
@end

@implementation BBFrameFullScreenWatch

- (void)willEnterFullScreen:(NSNotification *)notification
{
    (void) notification;
    if (owner)
        emit owner->entering();
}

/* Qt turns it off as the window's size limits change. It is turned on
   once each time: in full screen it won't stay on, and turning it on
   again as it went off looped until the stack ran out */
- (void)observeValueForKeyPath:(NSString *)keyPath ofObject:(id)object change:(NSDictionary *)change context:(void *)context
{
    (void) keyPath;
    (void) object;
    (void) change;
    (void) context;
    if (turningOn || button.enabled)
        return;
    turningOn      = YES;
    button.enabled = YES;
    turningOn      = NO;
}

@end

void
FrameFullScreen::take()
{
    NSWindow *frame = appKitWindow(target);
    NSButton *zoom  = [frame standardWindowButton:NSWindowZoomButton];
    auto     *held  = static_cast<BBFrameFullScreenWatch *>(native);
    if (!zoom || (held && (held->button == zoom) && (held->window == frame)))
        return;
    giveBack();

    held         = [[BBFrameFullScreenWatch alloc] init];
    held->owner  = this;
    held->button = [zoom retain];
    held->window = [frame retain];
    zoom.enabled = YES;
    [zoom addObserver:held forKeyPath:@"enabled" options:0 context:nullptr];
    [[NSNotificationCenter defaultCenter] addObserver:held
                                             selector:@selector(willEnterFullScreen:)
                                                 name:NSWindowWillEnterFullScreenNotification
                                               object:frame];
    native = held;
}

void
FrameFullScreen::giveBack()
{
    auto *held = static_cast<BBFrameFullScreenWatch *>(native);
    if (!held)
        return;
    native = nullptr;
    [[NSNotificationCenter defaultCenter] removeObserver:held];
    [held->button removeObserver:held forKeyPath:@"enabled"];
    [held->button release];
    [held->window release];
    held->owner = nullptr;
    [held release];
}

qreal
FrameFullScreen::systemCover() const
{
    NSWindow *frame  = appKitWindow(target);
    NSScreen *screen = frame.screen;
    if (!screen)
        return 0;
    const CGFloat titleBar = NSHeight([NSWindow frameRectForContentRect:NSMakeRect(0, 0, 100, 100) styleMask:NSWindowStyleMaskTitled]) - 100;
    const CGFloat menuBar  = std::max<CGFloat>(screen.safeAreaInsets.top, NSStatusBar.systemStatusBar.thickness);
    /* Both bars hang from the screen's top; a window under a camera
       housing starts below the menu bar's band */
    return std::max<CGFloat>(0, NSMaxY(frame.frame) - (NSMaxY(screen.frame) - menuBar - titleBar));
}
