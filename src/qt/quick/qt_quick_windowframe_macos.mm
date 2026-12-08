/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The merged frame on macOS, a NativeFrame
 *          (qt_quick_windowframe.hpp): the window's content reaches under
 *          a title bar without a background, as Qt's two hints for it ask,
 *          and an empty toolbar makes the title bar a toolbar's height, as
 *          the system has it for a tall bar and for a compact one (52 and
 *          40 points on macOS 27), so the system places its three buttons
 *          in the middle of the bar. The title is
 *          not drawn, but stays the window's for the Window menu and the
 *          Dock. Moving, resizing, tiling and full screen stay the
 *          system's; in full screen the toolbar hides with the menu bar,
 *          as Qt's window delegate is given to say. Qt resets the window's
 *          style as it likes; the title and the toolbar it never touches.
 *
 *          A move starts from a mouse-down made from where the mouse is,
 *          as Qt's own startSystemMove does since qtbase commit
 *          9b342ddf2a: the event AppKit is handling then may be another.
 *          AppKit keeps the mouse until its button comes up and Qt's view
 *          never hears of it, so the view is told.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_windowframe.hpp"
#include "qt_quick_appkit.hpp"

#include <QEvent>
#include <QPlatformSurfaceEvent>

#include <objc/runtime.h>

#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)

namespace {

/* AppKit keeps a window's toolbar in full screen, here an empty band over
   the window's top, unless the window's delegate says to hide it with the
   menu bar. Qt's delegate doesn't say: its class is given that answer,
   unless it has one of its own */
void
hideToolbarInFullScreen(id delegate)
{
    const SEL asked = @selector(window:willUseFullScreenPresentationOptions:);
    if (!delegate || [delegate respondsToSelector:asked])
        return;
    const objc_method_description method = protocol_getMethodDescription(@protocol(NSWindowDelegate), asked, NO, YES);
    IMP                           answer = imp_implementationWithBlock(^NSApplicationPresentationOptions(id, NSWindow *, NSApplicationPresentationOptions proposed) {
        return proposed | NSApplicationPresentationAutoHideToolbar;
                              });
    if (!method.types || !class_addMethod([delegate class], asked, answer, method.types))
        imp_removeBlock(answer);
}

class MacFrame final : public NativeFrame {
public:
    MacFrame(QWindow *window, bool tall)
        : NativeFrame(window)
        , tall(tall)
    {
        window->setFlags(window->flags() | Qt::ExpandedClientAreaHint | Qt::NoTitleBarBackgroundHint);
        window->installEventFilter(this);
        if (window->handle())
            dress();
    }

    bool  merged() const override { return true; }
    qreal barHeight() const override { return band; }
    qreal leftInset() const override { return buttons; }

    bool startMove() override
    {
        NSWindow *frame = nativeWindow();
        if (!frame || !(NSEvent.pressedMouseButtons & 1))
            return false;
        NSEvent *down = [NSEvent mouseEventWithType:NSEventTypeLeftMouseDown
                                           location:frame.mouseLocationOutsideOfEventStream
                                      modifierFlags:NSEvent.modifierFlags
                                          timestamp:NSProcessInfo.processInfo.systemUptime
                                       windowNumber:frame.windowNumber
                                            context:nil
                                        eventNumber:0
                                         clickCount:1
                                           pressure:1];
        [frame performWindowDragWithEvent:down];
        if (!(NSEvent.pressedMouseButtons & 1)) {
            NSEvent *up = [NSEvent mouseEventWithType:NSEventTypeLeftMouseUp
                                             location:frame.mouseLocationOutsideOfEventStream
                                        modifierFlags:NSEvent.modifierFlags
                                            timestamp:NSProcessInfo.processInfo.systemUptime
                                         windowNumber:frame.windowNumber
                                              context:nil
                                          eventNumber:0
                                           clickCount:1
                                             pressure:0];
            [NSApp postEvent:up atStart:NO];
        }
        return true;
    }

    /* What System Settings says a double-click on a title bar does: zoom,
       which fill counts as, minimise or nothing */
    void doubleClicked() override
    {
        NSWindow *frame = nativeWindow();
        if (!frame)
            return;
        NSUserDefaults *defaults = NSUserDefaults.standardUserDefaults;
        NSString       *action   = [defaults stringForKey:@"AppleActionOnDoubleClick"];
        if (!action)
            action = [defaults boolForKey:@"AppleMiniaturizeOnDoubleClick"] ? @"Minimize" : @"Maximize";
        if ([action isEqualToString:@"Minimize"])
            [frame performMiniaturize:nil];
        else if ([action isEqualToString:@"Maximize"] || [action isEqualToString:@"Fill"])
            [frame performZoom:nil];
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (watched != window)
            return false;
        switch (event->type()) {
            case QEvent::PlatformSurface:
                if (static_cast<QPlatformSurfaceEvent *>(event)->surfaceEventType() == QPlatformSurfaceEvent::SurfaceCreated)
                    dress();
                break;
            case QEvent::Resize:
            case QEvent::WindowStateChange:
            case QEvent::Expose:
                measure();
                break;
            default:
                break;
        }
        return false;
    }

private:
    NSWindow *nativeWindow() const { return appKitWindow(window); }

    /* The title and the toolbar, on each window Qt makes */
    void dress()
    {
        NSWindow *frame = nativeWindow();
        if (!frame)
            return;
        frame.titleVisibility = NSWindowTitleHidden;
        if (!frame.toolbar) {
            /* Without items or labels, which a toolbar may otherwise make
               room for */
            NSToolbar *toolbar              = [[NSToolbar alloc] initWithIdentifier:@"net.86box.frame"];
            toolbar.displayMode             = NSToolbarDisplayModeIconOnly;
            toolbar.allowsUserCustomization = NO;
            toolbar.autosavesConfiguration  = NO;
            frame.toolbar                   = toolbar;
            [toolbar release];
        }
        frame.toolbarStyle           = tall ? NSWindowToolbarStyleUnified : NSWindowToolbarStyleUnifiedCompact;
        frame.titlebarSeparatorStyle = NSTitlebarSeparatorStyleNone;
        hideToolbarInFullScreen(frame.delegate);
        measure();
    }

    /* The title bar's height, and how far right its buttons reach, as the
       system has them now; nothing in full screen, where they drop in
       with the menu bar */
    void measure()
    {
        NSWindow  *frame = nativeWindow();
        const bool full  = frame && (frame.styleMask & NSWindowStyleMaskFullScreen);
        qreal      high  = 0;
        qreal      reach = 0;
        if (frame && !full) {
            high           = NSMaxY(frame.contentView.frame) - NSMaxY(frame.contentLayoutRect);
            NSButton *zoom = [frame standardWindowButton:NSWindowZoomButton];
            if (zoom && !zoom.hidden)
                reach = NSMaxX([zoom convertRect:zoom.bounds toView:nil]);
        }
        if (qFuzzyCompare(high + 1, band + 1) && qFuzzyCompare(reach + 1, buttons + 1))
            return;
        band    = high;
        buttons = reach;
        emit changed();
    }

    const bool tall;
    /* The system's toolbar heights, until it says */
    qreal band    = tall ? 52 : 40;
    qreal buttons = 0;
};

}

/* Only AppKit's windows have the system's title bar to merge */
NativeFrame *
makeMacFrame(QWindow *window, bool tall)
{
    return appKitInUse() ? new MacFrame(window, tall) : nullptr;
}

#else

/* Qt before 6.9 cannot reach under the title bar: the system's frame
   stays */
NativeFrame *
makeMacFrame(QWindow *, bool)
{
    return nullptr;
}

#endif
