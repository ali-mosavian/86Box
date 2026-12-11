/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the lag meter on given times: each frame from the
 *          emulator to the draw, the swap and the screen, and each press
 *          until the guest's screen changes all over.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include <QCoreApplication>
#include <QImage>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QThread>

#include "qt_quick_lagmeter.hpp"
#include "qt_quick_screenpresents.hpp"

namespace {

constexpr qint64 ms = 1000;

const LagMeter::Samples dark { 0, 0, 0, 0, 0 };
const LagMeter::Samples light { 1, 1, 1, 1, 1 };
/* Changed at one point only: a cursor, or a screen filled halfway */
const LagMeter::Samples cursor { 1, 0, 0, 0, 0 };

}

TEST(LagMeter, TimesAFrameFromTheEmulatorToTheScreen)
{
    LagMeter meter;
    meter.published(1, 1 * ms, dark);
    meter.taken(1, 3 * ms);
    meter.swapped(5 * ms);
    meter.presented(1, 12 * ms);
    const QString line = meter.report(20 * ms);
    EXPECT_TRUE(line.contains("frames made 1 drawn 1")) << qPrintable(line);
    EXPECT_TRUE(line.contains("to draw ms avg 2.0")) << qPrintable(line);
    EXPECT_TRUE(line.contains("to swap ms avg 4.0")) << qPrintable(line);
    EXPECT_TRUE(line.contains("to screen ms avg 11.0")) << qPrintable(line);
}

TEST(LagMeter, CountsEachFrameOnceAndLeavesOutFramesNeverDrawn)
{
    LagMeter meter;
    meter.published(1, 0, dark);
    meter.published(2, 10 * ms, dark);
    meter.taken(2, 12 * ms);
    meter.swapped(14 * ms);
    meter.swapped(30 * ms);
    meter.presented(2, 20 * ms);
    meter.presented(2, 40 * ms);
    meter.presented(3, 0);
    const QString line = meter.report(50 * ms);
    EXPECT_TRUE(line.contains("frames made 2 drawn 1")) << qPrintable(line);
    EXPECT_TRUE(line.contains("to swap ms avg 4.0 p50 4.0 p95 4.0 max 4.0")) << qPrintable(line);
    EXPECT_TRUE(line.contains("to screen ms avg 10.0 p50 10.0 p95 10.0 max 10.0")) << qPrintable(line);
}

/* The window's presents tell when each frame reached the screen, as a Metal
   drawable does on macOS */
TEST(LagMeter, TimesFramesToTheScreenByTheWindowsPresents)
{
    LagMeter     meter;
    QQuickWindow window;
    meter.watchWindow(&window);
    meter.published(1, 1 * ms, dark);
    meter.taken(1, 3 * ms);
    ScreenPresents::of(&window)->drawing()(12 * ms);
    const QString line = meter.report(20 * ms);
    EXPECT_TRUE(line.contains("to screen ms avg 11.0")) << qPrintable(line);
}

/* A window drawing a frame it drew already shows as more swaps than frames */
TEST(LagMeter, CountsEverySwap)
{
    LagMeter meter;
    meter.published(1, 0, dark);
    meter.taken(1, 2 * ms);
    meter.swapped(4 * ms);
    meter.swapped(9 * ms);
    const QString line = meter.report(20 * ms);
    EXPECT_TRUE(line.contains("frames made 1 drawn 1 swaps 2")) << qPrintable(line);
}

TEST(LagMeter, TimesAPressUntilTheScreenChangesAllOver)
{
    LagMeter meter;
    meter.published(1, 0, dark);
    meter.pressed(10 * ms);
    meter.published(2, 20 * ms, cursor);
    meter.published(3, 40 * ms, { 1, 1, 1, 1, 1 });
    meter.taken(3, 42 * ms);
    meter.swapped(45 * ms);
    meter.presented(3, 55 * ms);
    const QString line = meter.report(60 * ms);
    EXPECT_TRUE(line.contains("presses 1 answered 1")) << qPrintable(line);
    EXPECT_TRUE(line.contains("press to frame ms avg 30.0")) << qPrintable(line);
    EXPECT_TRUE(line.contains("press to swap ms avg 35.0")) << qPrintable(line);
    EXPECT_TRUE(line.contains("press to screen ms avg 45.0")) << qPrintable(line);
}

/* A guest that never answers leaves no press for a later change to take */
TEST(LagMeter, GivesUpOnAPressNotAnsweredInTime)
{
    LagMeter meter;
    meter.published(1, 0, dark);
    meter.pressed(10 * ms);
    meter.published(2, 10 * ms + LagMeter::answerWithin + 1, light);
    const QString line = meter.report(2000 * ms);
    EXPECT_TRUE(line.contains("presses 1 answered 0 unanswered 1")) << qPrintable(line);
    EXPECT_TRUE(line.contains("press to frame -")) << qPrintable(line);
}

TEST(LagMeter, StartsOverAfterEachReport)
{
    LagMeter meter;
    meter.published(1, 0, dark);
    meter.taken(1, 2 * ms);
    meter.report(10 * ms);
    const QString line = meter.report(20 * ms);
    EXPECT_TRUE(line.contains("frames made 0 drawn 0")) << qPrintable(line);
    EXPECT_TRUE(line.contains("to draw -")) << qPrintable(line);
}

TEST(LagMeter, SamplesTheMiddleAndFourPointsAround)
{
    QImage frame(8, 8, QImage::Format_RGB32);
    frame.fill(qRgb(0, 0, 0));
    frame.setPixel(4, 4, qRgb(1, 0, 0));
    frame.setPixel(2, 2, qRgb(2, 0, 0));
    frame.setPixel(6, 2, qRgb(3, 0, 0));
    frame.setPixel(2, 6, qRgb(4, 0, 0));
    frame.setPixel(6, 6, qRgb(5, 0, 0));
    EXPECT_EQ(LagMeter::samples(frame),
              (LagMeter::Samples { qRgb(1, 0, 0), qRgb(2, 0, 0), qRgb(3, 0, 0), qRgb(4, 0, 0), qRgb(5, 0, 0) }));
    EXPECT_EQ(LagMeter::samples(QImage()), LagMeter::Samples {});
}

TEST(LagMeter, TimesHowLongEventsWaitForTheWindow)
{
    LagMeter meter;
    meter.waited(1 * ms);
    meter.waited(3 * ms);
    const QString line = meter.report(10 * ms);
    EXPECT_TRUE(line.contains("input wait ms avg 2.0")) << qPrintable(line);
}

/* While the window's thread is busy, input waits for it */
TEST(EventWaitProbe, TimesEventsWaitingForABusyThread)
{
    LagMeter meter;
    {
        EventWaitProbe probe(&meter);
        QThread::msleep(40);
        QCoreApplication::sendPostedEvents(&probe);
    }
    const QString                 line  = meter.report(LagMeter::now());
    const QRegularExpressionMatch match = QRegularExpression("input wait ms .* max ([0-9.]+)").match(line);
    ASSERT_TRUE(match.hasMatch()) << qPrintable(line);
    EXPECT_GE(match.captured(1).toDouble(), 30.0) << qPrintable(line);
}
