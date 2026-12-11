/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of WindowPlace: a window beside another stays inside the
 *          free area with its title bar showing, and a kept place counts
 *          only on a screen.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include <QGuiApplication>
#include <QScreen>

#include "qt_quick_windowplace.hpp"
#include "qstring_print.hpp"

namespace {

const QRect desktop(0, 0, 1920, 1040);
const QSize frame(660, 520);

}

TEST(WindowPlace, GoesOnTheRightWhenThereIsRoom)
{
    EXPECT_EQ(WindowPlace::beside(QRect(100, 80, 800, 600), frame, desktop), QRect(QPoint(916, 80), frame));
}

TEST(WindowPlace, GoesOnTheLeftWhenOnlyThatHasRoom)
{
    EXPECT_EQ(WindowPlace::beside(QRect(1100, 80, 800, 600), frame, desktop), QRect(QPoint(1100 - 16 - 660, 80), frame));
}

TEST(WindowPlace, StaysInsideTheFreeAreaWhenNeitherSideHasRoom)
{
    EXPECT_EQ(WindowPlace::beside(QRect(300, 600, 1300, 900), frame, desktop), QRect(QPoint(1920 - 660, 1040 - 520), frame));
}

TEST(WindowPlace, KeepsItsTitleBarOnTheScreen)
{
    // Beside a window pushed above the top of the free area
    const QRect below(0, 32, 1920, 1008);
    EXPECT_EQ(WindowPlace::beside(QRect(100, -200, 800, 600), frame, below).top(), 32);
    // Larger than the free area: its top-left corner shows
    EXPECT_EQ(WindowPlace::beside(QRect(100, 80, 800, 600), QSize(2400, 1400), below).topLeft(), QPoint(0, 32));
}

TEST(WindowPlace, AKeptPlaceCountsOnlyOnAScreen)
{
    const QRect screen = QGuiApplication::primaryScreen()->availableGeometry();
    EXPECT_TRUE(WindowPlace::reachable(QRect(screen.topLeft() + QPoint(20, 40), QSize(320, 200))));
    EXPECT_FALSE(WindowPlace::reachable(QRect(screen.right() + 4000, 40, 320, 200)));
    // Nothing kept
    EXPECT_FALSE(WindowPlace::reachable(QRect()));
}
