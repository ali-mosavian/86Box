/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of WindowHold, offscreen: a held window goes to each new
 *          size in one step, its limits with it, and let go it keeps its
 *          size down to its smallest.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "machine_ui_helpers.hpp"
#include "qstring_print.hpp"
#include "qt_quick_windowhold.hpp"

using namespace machineui;

namespace {

class WindowHoldTest : public ::testing::Test {
protected:
    void SetUp() override
    {
        window.resize(500, 400);
        window.show();
        settle(&window);
        hold.setSmallest(QSize(300, 200));
        hold.setWindow(&window);
        settle(&window);
    }

    /* Holds the window at size and lists the sizes it went through */
    QList<QSize> holdAt(const QSize &size)
    {
        WindowSizes sizes(&window);
        hold.setSize(size);
        settle(&window);
        return sizes.seen;
    }

    QQuickWindow window;
    WindowHold   hold;
};

}

TEST_F(WindowHoldTest, LetGoItKeepsItsSizeDownToItsSmallest)
{
    EXPECT_EQ(window.size(), QSize(500, 400));
    EXPECT_EQ(window.minimumSize(), QSize(300, 200));
    EXPECT_GT(window.maximumWidth(), 10000);
    EXPECT_GT(window.maximumHeight(), 10000);
}

TEST_F(WindowHoldTest, HeldItGoesToEachSizeInOneStep)
{
    for (const QSize size : { QSize(640, 474), QSize(720, 424), QSize(484, 474), QSize(800, 600), QSize(320, 240) }) {
        EXPECT_EQ(holdAt(size), QList<QSize> { size });
        EXPECT_EQ(window.minimumSize(), size);
        EXPECT_EQ(window.maximumSize(), size);
    }
}

TEST_F(WindowHoldTest, AnEmptySizeLetsItGoWhereItWas)
{
    holdAt(QSize(640, 474));
    EXPECT_TRUE(holdAt(QSize(0, 0)).isEmpty());
    EXPECT_EQ(window.size(), QSize(640, 474));
    EXPECT_EQ(window.minimumSize(), QSize(300, 200));
    EXPECT_GT(window.maximumWidth(), 10000);
}

/* A hidden window takes the size, to show at it */
TEST(WindowHold, AHiddenWindowTakesItsSizeBeforeItShows)
{
    QQuickWindow window;
    WindowHold   hold;
    hold.setWindow(&window);
    hold.setSize(QSize(640, 474));
    EXPECT_EQ(window.size(), QSize(640, 474));
    window.show();
    settle(&window);
    EXPECT_EQ(window.size(), QSize(640, 474));
}
