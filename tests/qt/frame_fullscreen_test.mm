/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of FrameFullScreen on macOS: the green title-bar button of
 *          a window held at one size stays on and keeps the system's own
 *          full screen, which is told as it begins. The windows are made
 *          but never shown.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "qt_quick_framefullscreen.hpp"

#include <QGuiApplication>
#include <QSignalSpy>
#include <QWindow>

#import <AppKit/AppKit.h>

/* Holds the green button off whenever it is turned on, as macOS does in
   full screen, where the button is the system's */
@interface BBHoldsOff : NSObject
@end

@implementation BBHoldsOff

- (void)observeValueForKeyPath:(NSString *)keyPath ofObject:(id)object change:(NSDictionary *)change context:(void *)context
{
    (void) keyPath;
    (void) change;
    (void) context;
    NSButton *button = object;
    if (button.enabled)
        button.enabled = NO;
}

@end

namespace {

/* Held at one size, as a machine's window fitting its guest */
void
hold(QWindow &window, const QSize &size)
{
    window.setMaximumSize(window.maximumSize().expandedTo(size));
    window.setMinimumSize(size);
    window.setMaximumSize(size);
}

NSWindow *
frameOf(QWindow &window)
{
    return reinterpret_cast<NSView *>(window.winId()).window;
}

NSButton *
greenButton(QWindow &window)
{
    return [frameOf(window) standardWindowButton:NSWindowZoomButton];
}

/* What the system says as it begins full screen, by any of its ways */
void
beginFullScreen(QWindow &window)
{
    [[NSNotificationCenter defaultCenter] postNotificationName:NSWindowWillEnterFullScreenNotification object:frameOf(window)];
}
}

TEST(FrameFullScreen, KeepsTheGreenButtonOnAtAFixedSize)
{
    QWindow window;
    hold(window, { 640, 480 });
    window.create();
    NSButton *green = greenButton(window);
    ASSERT_NE(green, nil);
    // What Qt does on its own
    EXPECT_FALSE(green.enabled);
    const id  systemTarget = green.target;
    const SEL systemAction = green.action;

    FrameFullScreen frame;
    frame.setWindow(&window);
    EXPECT_TRUE(green.enabled);
    // As the guest's mode changes
    hold(window, { 800, 600 });
    EXPECT_TRUE(green.enabled);

    // The system's own full screen, as on any window
    EXPECT_EQ(green.target, systemTarget);
    EXPECT_TRUE(green.action == systemAction);
}

/* Qt turns the button off as a window enters full screen, where it won't
   stay on: turning it back on each time it went off looped until the
   stack ran out */
TEST(FrameFullScreen, DoesntFightTheSystemForTheButton)
{
    QWindow window;
    hold(window, { 640, 480 });
    window.create();
    NSButton *green = greenButton(window);
    ASSERT_NE(green, nil);
    FrameFullScreen frame;
    frame.setWindow(&window);
    BBHoldsOff *system = [[BBHoldsOff alloc] init];
    [green addObserver:system forKeyPath:@"enabled" options:0 context:nullptr];
    green.enabled = NO;
    EXPECT_FALSE(green.enabled);
    [green removeObserver:system forKeyPath:@"enabled"];
    [system release];
    // Out of full screen, it stays on again
    hold(window, { 800, 600 });
    EXPECT_TRUE(green.enabled);
}

TEST(FrameFullScreen, SaysAsTheSystemBeginsFullScreen)
{
    QWindow window;
    QWindow other;
    hold(window, { 640, 480 });
    window.create();
    other.create();
    FrameFullScreen frame;
    frame.setWindow(&window);
    QSignalSpy entering(&frame, &FrameFullScreen::entering);
    beginFullScreen(other);
    EXPECT_EQ(entering.count(), 0);
    beginFullScreen(window);
    EXPECT_EQ(entering.count(), 1);
}

/* The menu bar and title bar drop over a window only in full screen */
TEST(FrameFullScreen, NothingCoversAWindowOutOfFullScreen)
{
    QWindow window;
    window.resize(640, 480);
    window.create();
    FrameFullScreen frame;
    frame.setWindow(&window);
    EXPECT_EQ(frame.coveredTop(), 0);
}

TEST(FrameFullScreen, TakesTheButtonOnceTheWindowHasOne)
{
    QWindow         window;
    FrameFullScreen frame;
    frame.setWindow(&window);
    hold(window, { 640, 480 });
    window.create();
    NSButton *green = greenButton(window);
    ASSERT_NE(green, nil);
    EXPECT_TRUE(green.enabled);
}

TEST(FrameFullScreen, LetsGoWhenGone)
{
    QWindow window;
    hold(window, { 640, 480 });
    window.create();
    NSButton *green = greenButton(window);
    ASSERT_NE(green, nil);
    {
        FrameFullScreen frame;
        frame.setWindow(&window);
    }
    // Nothing listens for it any more
    beginFullScreen(window);
    // Qt's own way again
    hold(window, { 800, 600 });
    EXPECT_FALSE(green.enabled);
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
