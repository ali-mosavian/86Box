/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of VSync on macOS for windows drawn with Metal, on this
 *          Mac's display: whether a window's Metal layer waits for the
 *          display's refresh to show a frame. Skipped without a display.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "qt_machine_graphics.hpp"

#include <QGuiApplication>
#include <QQuickWindow>
#include <QSignalSpy>

#include <optional>

#import <AppKit/AppKit.h>
#import <QuartzCore/CAMetalLayer.h>

namespace {

/* Shows a window until it has drawn a frame: whether its Metal layer waits
   for the display then, or nothing without a display */
std::optional<bool>
layerWaits()
{
    QQuickWindow window;
    window.setColor(Qt::black);
    window.resize(64, 64);
    window.show();
    QSignalSpy swapped(&window, &QQuickWindow::frameSwapped);
    if (!swapped.wait(5000))
        return std::nullopt;
    CALayer *layer = reinterpret_cast<NSView *>(window.winId()).layer;
    if (![layer isKindOfClass:[CAMetalLayer class]])
        return std::nullopt;
    return bool(((CAMetalLayer *) layer).displaySyncEnabled);
}

}

/* With VSync off, a Metal window held each frame for the display's refresh,
   up to three of them: about 47 ms from the emulator to the screen, against
   12 ms when its layer shows them at once. In one test: Qt Quick keeps the
   API it starts with, and VSync off stays on for the windows after it. */
TEST(MetalLayer, OnlyVSyncOffShowsFramesAtOnce)
{
    MachineGraphics::apply(QSGRendererInterface::Metal, true, -1);
    const std::optional<bool> withVSync = layerWaits();
    if (!withVSync)
        GTEST_SKIP() << "no display to draw on";
    EXPECT_TRUE(*withVSync);

    MachineGraphics::apply(QSGRendererInterface::Metal, false, -1);
    EXPECT_EQ(layerWaits(), std::optional<bool>(false));
}

int
main(int argc, char **argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    QGuiApplication app(argc, argv);
    return RUN_ALL_TESTS();
}
