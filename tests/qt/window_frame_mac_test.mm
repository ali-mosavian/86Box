/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the merged frame on macOS's own windows: the content
 *          reaches under a title bar a toolbar's height, the system's
 *          buttons keep their place and the bar's clicks reach the window's
 *          view. The windows are made but never shown.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "qt_quick_windowframe.hpp"

#include <QGuiApplication>
#include <QWindow>

#import <AppKit/AppKit.h>

namespace {

NSWindow *
frameOf(QWindow &window)
{
    return reinterpret_cast<NSView *>(window.winId()).window;
}

/* The view a click at a point of the window, from its top left, goes to,
   as when the window shows: Qt hides its view until then */
NSView *
hitAt(QWindow &window, const QPointF &at)
{
    NSView *whole                      = frameOf(window).contentView.superview;
    frameOf(window).contentView.hidden = NO;
    return [whole hitTest:NSMakePoint(at.x(), NSHeight(whole.bounds) - at.y())];
}

/* How high the system has the title bar now */
qreal
titleBarHeight(QWindow &window)
{
    NSWindow *frame = frameOf(window);
    return NSMaxY(frame.contentView.frame) - NSMaxY(frame.contentLayoutRect);
}

/* A merged frame on a window of 640 by 480, before Qt makes its NSWindow */
NativeFrame *
merge(QWindow &window, bool tall)
{
    window.resize(640, 480);
    NativeFrame *frame = NativeFrame::of(&window, tall);
    window.create();
    return frame;
}

}

/* A tall bar, as the Library's, is the system's toolbar height, a compact
   one, as a machine's, its compact toolbar's, with no room for labels; the
   heights are the system's own (52 and 40 on macOS 27). Nothing is added
   above the bar. */
TEST(MacWindowFrame, TheBarIsAToolbarsHeight)
{
    QWindow      tall;
    NativeFrame *tallFrame = merge(tall, true);
    ASSERT_TRUE(tallFrame->merged());
    EXPECT_EQ(frameOf(tall).toolbarStyle, NSWindowToolbarStyleUnified);
    EXPECT_EQ(tallFrame->barHeight(), titleBarHeight(tall));
    EXPECT_GE(tallFrame->barHeight(), 50);
    EXPECT_LE(tallFrame->barHeight(), 56);

    QWindow      compact;
    NativeFrame *compactFrame = merge(compact, false);
    EXPECT_EQ(frameOf(compact).toolbarStyle, NSWindowToolbarStyleUnifiedCompact);
    EXPECT_EQ(compactFrame->barHeight(), titleBarHeight(compact));
    EXPECT_GE(compactFrame->barHeight(), 38);
    EXPECT_LT(compactFrame->barHeight(), tallFrame->barHeight());

    /* The window is as high as its content: no title bar above */
    EXPECT_EQ(NSHeight(frameOf(compact).frame), 480);
    EXPECT_TRUE(frameOf(compact).styleMask & NSWindowStyleMaskFullSizeContentView);
    EXPECT_TRUE(frameOf(compact).titlebarAppearsTransparent);
}

/* The three buttons stay the system's, where it puts them; the bar leaves
   them room */
TEST(MacWindowFrame, TheSystemsButtonsHaveTheirRoom)
{
    QWindow      window;
    NativeFrame *frame = merge(window, false);
    NSButton    *close = [frameOf(window) standardWindowButton:NSWindowCloseButton];
    NSButton    *zoom  = [frameOf(window) standardWindowButton:NSWindowZoomButton];
    ASSERT_NE(close, nil);
    ASSERT_NE(zoom, nil);
    EXPECT_FALSE(close.hidden);
    EXPECT_EQ(frame->leftInset(), NSMaxX([zoom convertRect:zoom.bounds toView:nil]));
    EXPECT_GT(frame->leftInset(), 50);
    EXPECT_LT(frame->leftInset(), 100);
    /* In the middle of the bar */
    const NSRect place = [close convertRect:close.bounds toView:nil];
    EXPECT_NEAR(NSHeight(frameOf(window).contentView.frame) - NSMidY(place), frame->barHeight() / 2, 2);
}

/* Clicks on the bar reach the window's view, so its controls work and its
   empty room moves the window; the system's buttons take their own */
TEST(MacWindowFrame, TheBarsClicksReachTheWindow)
{
    QWindow window;
    merge(window, true);
    NSView *content = frameOf(window).contentView;

    NSView *bar = hitAt(window, { 320, 20 });
    ASSERT_NE(bar, nil);
    EXPECT_TRUE([bar isDescendantOf:content]) << bar.className.UTF8String;

    NSButton    *close  = [frameOf(window) standardWindowButton:NSWindowCloseButton];
    const NSRect place  = [close convertRect:close.bounds toView:nil];
    NSView      *button = hitAt(window, { NSMidX(place), NSHeight(content.frame) - NSMidY(place) });
    EXPECT_TRUE([button isDescendantOf:close]) << button.className.UTF8String;
}

/* The title is not drawn, but stays the window's, for the Window menu and
   the Dock */
TEST(MacWindowFrame, TheTitleStaysTheWindows)
{
    QWindow window;
    merge(window, false);
    window.setTitle(QStringLiteral("MS-DOS 6.22"));
    EXPECT_EQ(frameOf(window).titleVisibility, NSWindowTitleHidden);
    EXPECT_STREQ(frameOf(window).title.UTF8String, "MS-DOS 6.22");
}

/* Qt sets the window's style again as its flags change; the frame stays */
TEST(MacWindowFrame, QtsRestylingKeepsTheFrame)
{
    QWindow window;
    merge(window, false);
    window.setFlags(window.flags() | Qt::WindowStaysOnTopHint);
    EXPECT_TRUE(frameOf(window).styleMask & NSWindowStyleMaskFullSizeContentView);
    EXPECT_TRUE(frameOf(window).titlebarAppearsTransparent);
    EXPECT_EQ(frameOf(window).titleVisibility, NSWindowTitleHidden);
    EXPECT_NE(frameOf(window).toolbar, nil);
}

/* AppKit keeps a window's toolbar in full screen, here an empty band over
   the window's top, unless the window's delegate says to hide it with the
   menu bar; the window's own toolbar stays as it was */
TEST(MacWindowFrame, TheToolbarHidesWithTheMenuBarInFullScreen)
{
    QWindow window;
    merge(window, false);
    NSWindow                              *frame    = frameOf(window);
    const SEL                              asked    = @selector(window:willUseFullScreenPresentationOptions:);
    const NSApplicationPresentationOptions proposed = NSApplicationPresentationFullScreen | NSApplicationPresentationAutoHideMenuBar
        | NSApplicationPresentationAutoHideDock;
    ASSERT_TRUE([frame.delegate respondsToSelector:asked]);
    const NSApplicationPresentationOptions used = [(id) frame.delegate window:frame willUseFullScreenPresentationOptions:proposed];
    EXPECT_EQ(used, proposed | NSApplicationPresentationAutoHideToolbar);
    EXPECT_TRUE(frame.toolbar.visible);
}

/* System keeps the system's title bar */
TEST(MacWindowFrame, SystemKeepsTheTitleBar)
{
    NativeFrame::readSettingWith([] { return int(FramePolicy::Choice::System); });
    QWindow      window;
    NativeFrame *frame = merge(window, false);
    NativeFrame::readSettingWith({});
    EXPECT_FALSE(frame->merged());
    EXPECT_FALSE(frameOf(window).styleMask & NSWindowStyleMaskFullSizeContentView);
    EXPECT_EQ(frameOf(window).toolbar, nil);
}

int
main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
