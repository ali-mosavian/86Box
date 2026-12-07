/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The green title-bar button of a window on macOS, taken over for
 *          FrameFullScreen (qt_quick_framefullscreen.hpp): it stays on,
 *          though Qt turns it off whenever the window's size limits make
 *          its size fixed, and a press says pressed instead of the
 *          system's own full screen, which keeps a fixed size.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_framefullscreen.hpp"

#import <AppKit/AppKit.h>

/* The button's target while taken, and what it had before */
@interface BBFrameFullScreenTarget : NSObject {
@public
    FrameFullScreen *owner;
    NSButton        *button;
    id               formerTarget;
    SEL              formerAction;
}
@end

@implementation BBFrameFullScreenTarget

- (void)press:(id)sender
{
    (void) sender;
    if (owner)
        emit owner->pressed();
}

/* Qt turns it off as the window's size limits change */
- (void)observeValueForKeyPath:(NSString *)keyPath ofObject:(id)object change:(NSDictionary *)change context:(void *)context
{
    (void) keyPath;
    (void) object;
    (void) change;
    (void) context;
    if (!button.enabled)
        button.enabled = YES;
}

@end

void
FrameFullScreen::take()
{
    if (!target || !target->handle())
        return;
    NSView   *view = reinterpret_cast<NSView *>(target->winId());
    NSButton *zoom = [view.window standardWindowButton:NSWindowZoomButton];
    auto     *held = static_cast<BBFrameFullScreenTarget *>(native);
    if (!zoom || (held && (held->button == zoom)))
        return;
    giveBack();

    held               = [[BBFrameFullScreenTarget alloc] init];
    held->owner        = this;
    held->button       = [zoom retain];
    held->formerTarget = zoom.target;
    held->formerAction = zoom.action;
    zoom.target        = held;
    zoom.action        = @selector(press:);
    zoom.enabled       = YES;
    [zoom addObserver:held forKeyPath:@"enabled" options:0 context:nullptr];
    native = held;
}

void
FrameFullScreen::giveBack()
{
    auto *held = static_cast<BBFrameFullScreenTarget *>(native);
    if (!held)
        return;
    native         = nullptr;
    NSButton *zoom = held->button;
    [zoom removeObserver:held forKeyPath:@"enabled"];
    if (zoom.target == held) {
        zoom.target = held->formerTarget;
        zoom.action = held->formerAction;
    }
    [zoom release];
    held->owner = nullptr;
    [held release];
}
