/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of how the Library window's place, size and list width
 *          are kept in the manager's settings.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "qstring_print.hpp"
#include "qt_vmmanager_keptwindow.hpp"

/* The keys read as the old manager wrote them */
TEST(KeptWindow, ReadsTheKeysTheManagerWrote)
{
    const auto kept = KeptWindow::read({ QStringLiteral("100, 120, 1000, 700"), QStringLiteral("1"), QStringLiteral("420, 580") });
    ASSERT_TRUE(kept.has_value());
    EXPECT_EQ(kept->place, QRect(100, 120, 1000, 700));
    EXPECT_TRUE(kept->maximized);
    EXPECT_EQ(kept->listWidth, 420);

    const auto plain = KeptWindow::read({ QStringLiteral("10,20,900,600"), QString(), QString() });
    ASSERT_TRUE(plain.has_value());
    EXPECT_FALSE(plain->maximized);
    EXPECT_EQ(plain->listWidth, 0);
}

/* Nothing kept, or a place that does not read, is no place */
TEST(KeptWindow, NothingKeptIsNoPlace)
{
    EXPECT_FALSE(KeptWindow::read({}).has_value());
    EXPECT_FALSE(KeptWindow::read({ QStringLiteral("100, 120"), QStringLiteral("1"), QString() }).has_value());
    EXPECT_FALSE(KeptWindow::read({ QStringLiteral("a, b, c, d"), QString(), QString() }).has_value());
    EXPECT_FALSE(KeptWindow::read({ QStringLiteral("0, 0, 0, 0"), QString(), QString() }).has_value());
}

/* What is written reads back the same */
TEST(KeptWindow, WritesWhatItReads)
{
    const KeptWindow::Kept kept { QRect(50, 60, 1100, 700), false, 450 };
    const KeptWindow::Keys keys = KeptWindow::write(kept);
    EXPECT_EQ(keys.coordinates, QStringLiteral("50, 60, 1100, 700"));
    EXPECT_EQ(keys.maximized, QString());
    EXPECT_EQ(keys.splitter, QStringLiteral("450, 650"));

    const auto back = KeptWindow::read(keys);
    ASSERT_TRUE(back.has_value());
    EXPECT_EQ(back->place, kept.place);
    EXPECT_EQ(back->maximized, kept.maximized);
    EXPECT_EQ(back->listWidth, kept.listWidth);
}
