/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of ScreenPresents, fed frames by hand as the system's
 *          hook would: when a window counts as behind the screen, when it
 *          has caught up, and what its watcher hears.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "qt_quick_screenpresents.hpp"

#include <QCoreApplication>
#include <QQuickWindow>
#include <QSignalSpy>

#include <vector>

TEST(ScreenPresents, IsOnePerWindow)
{
    QQuickWindow    window;
    ScreenPresents *presents = ScreenPresents::of(&window);
    EXPECT_EQ(ScreenPresents::of(&window), presents);
    QQuickWindow other;
    EXPECT_NE(ScreenPresents::of(&other), presents);
}

TEST(ScreenPresents, IsBehindUntilTheLastFrameDrawnReachesTheScreen)
{
    QQuickWindow    window;
    ScreenPresents *presents = ScreenPresents::of(&window);
    QSignalSpy      caughtUp(presents, &ScreenPresents::caughtUp);
    EXPECT_FALSE(presents->behind());
    const ScreenPresents::Shown shown = presents->drawing();
    EXPECT_TRUE(presents->behind());
    shown(5000);
    EXPECT_FALSE(presents->behind());
    /* Told on the window's thread */
    EXPECT_EQ(caughtUp.count(), 0);
    QCoreApplication::processEvents();
    EXPECT_EQ(caughtUp.count(), 1);
}

TEST(ScreenPresents, AnEarlierFrameReachingTheScreenLeavesItBehind)
{
    QQuickWindow                window;
    ScreenPresents             *presents = ScreenPresents::of(&window);
    QSignalSpy                  caughtUp(presents, &ScreenPresents::caughtUp);
    const ScreenPresents::Shown first  = presents->drawing();
    const ScreenPresents::Shown second = presents->drawing();
    first(5000);
    QCoreApplication::processEvents();
    EXPECT_TRUE(presents->behind());
    EXPECT_EQ(caughtUp.count(), 0);
    second(6000);
    QCoreApplication::processEvents();
    EXPECT_FALSE(presents->behind());
    EXPECT_EQ(caughtUp.count(), 1);
}

TEST(ScreenPresents, AFrameNeverShownEndsTheWaitToo)
{
    QQuickWindow    window;
    ScreenPresents *presents = ScreenPresents::of(&window);
    presents->drawing()(0);
    EXPECT_FALSE(presents->behind());
}

TEST(ScreenPresents, TellsItsWatcherWhenEachFrameReachedTheScreen)
{
    QQuickWindow                        window;
    ScreenPresents                     *presents = ScreenPresents::of(&window);
    std::vector<std::pair<int, qint64>> heard;
    int                                 frames = 0;
    presents->setWatcher([&] {
        const int frame = ++frames;
        return ScreenPresents::Shown([&heard, frame](qint64 at) { heard.emplace_back(frame, at); });
    });
    const ScreenPresents::Shown first  = presents->drawing();
    const ScreenPresents::Shown second = presents->drawing();
    second(9000);
    first(0);
    const std::vector<std::pair<int, qint64>> expected {
        { 2, 9000 },
        { 1, 0    }
    };
    EXPECT_EQ(heard, expected);
}

/* The system may tell long after the window closed */
TEST(ScreenPresents, NewsAfterItIsGoneIsDropped)
{
    ScreenPresents::Shown shown;
    {
        QQuickWindow window;
        shown = ScreenPresents::of(&window)->drawing();
    }
    shown(5000);
    QCoreApplication::processEvents();
    SUCCEED();
}
