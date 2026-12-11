/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the status indicators' access counts: how often each
 *          kind of device reported use, apart from the latched flags the
 *          device strip takes.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

extern "C" {
#include <86box/indicator.h>

/* indicator.c announces medium changes; nothing listens here */
void
ui_notify(int)
{
}
}

/* Every report of use counts, also while the flag is still latched from
   the last one: the count moves only while the device is used */
TEST(IndicatorAccesses, EveryReportOfUseCounts)
{
    const uint32_t before = indicator_accesses(IND_HDD);
    indicator_set(IND_HDD, 0, IND_READ, 1);
    indicator_set(IND_HDD, 0, IND_READ, 1);
    indicator_set(IND_HDD, 1, IND_WRITE, 1);
    EXPECT_EQ(indicator_accesses(IND_HDD), before + 3);
}

/* Taking the latched flags, as the strip does, leaves the count alone, and
   a device going quiet adds nothing */
TEST(IndicatorAccesses, TakingAndClearingLeaveTheCount)
{
    indicator_set(IND_FLOPPY, 0, IND_READ, 1);
    const uint32_t used = indicator_accesses(IND_FLOPPY);
    indicator_take(IND_FLOPPY, 0, IND_ACCESS);
    indicator_set(IND_FLOPPY, 0, IND_READ, 0);
    indicator_set(IND_FLOPPY, 0, IND_EMPTY, 1);
    EXPECT_EQ(indicator_accesses(IND_FLOPPY), used);
}

/* Each kind counts apart, and an indicator that isn't there counts nothing */
TEST(IndicatorAccesses, EachKindCountsApart)
{
    const uint32_t cd  = indicator_accesses(IND_CDROM);
    const uint32_t net = indicator_accesses(IND_NETWORK);
    indicator_set(IND_NETWORK, 0, IND_READ, 1);
    indicator_set(IND_CDROM, 1000, IND_READ, 1);
    EXPECT_EQ(indicator_accesses(IND_CDROM), cd);
    EXPECT_EQ(indicator_accesses(IND_NETWORK), net + 1);
    EXPECT_EQ(indicator_accesses(IND_KIND_MAX), 0u);
}
