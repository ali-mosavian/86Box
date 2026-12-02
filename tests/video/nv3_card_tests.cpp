/*
 *  Copyright (C) 2026  The DOSBox-X Team
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License along
 *  with this program; if not, write to the Free Software Foundation, Inc.,
 *  51 Franklin Street, Fifth Floor, Boston, MA 02110-1301, USA.
 */

#include <gtest/gtest.h>

#include <fstream>
#include <sstream>
#include <string>

#if defined(__APPLE__) || defined(__linux__)
#    include <stdlib.h>
#    include <sys/wait.h>
#    include <unistd.h>
#endif
#if defined(__APPLE__)
#    include <mach-o/dyld.h>
#endif

#include "nv3_test_rig.h"
#include "../../src/video/nv3/nv3_card_api.h"

namespace Nv3Test {
namespace {

    TEST(NV3Card, ProbeReadsDecodeAsTheDriverExpects)
    {
        Rig r;
        EXPECT_EQ(0x00030110u, r.rd(PMC_BASE + PMC_BOOT_0));
        const uint32_t boot = r.rd(PFB_BASE + PFB_BOOT_0);
        EXPECT_EQ(2u, boot & 3u) << "riva_hw.c reads RAM_AMOUNT 2 as 4 MB";
        EXPECT_EQ(0u, boot & 0x20u);
        EXPECT_NE(0u, r.rd(PEXTDEV_BASE) & 0x40u) << "14.318 MHz crystal strap";

        Rig zx(true, 8u << 20);
        EXPECT_EQ(0x00030120u, zx.rd(PMC_BASE + PMC_BOOT_0));
        EXPECT_EQ(0u, zx.rd(PFB_BASE + PFB_BOOT_0) & 0x23u) << "RAM_AMOUNT 0 without bit 5 is 8 MB";
        EXPECT_EQ(0x0019, zx.card.deviceId());
    }

    TEST(NV3Card, DriverInitLeavesTheFifoEmptyAndIdle)
    {
        Rig r;
        r.driverInit();
        r.method(0, 0, H_ROP);
        r.method(1, 0, H_CLIP);
        r.method(2, 0, H_PATTERN);
        EXPECT_EQ(0x7Cu, r.freeCount()) << "riva_hw.c records this as FifoEmptyCount";
        EXPECT_EQ(0u, r.rd(PFIFO_BASE + PFIFO_INTR_0));
        EXPECT_EQ(0u, r.rd(PGRAPH_BASE + PGRAPH_INTR));
        EXPECT_EQ(0u, r.rd(PGRAPH_BASE + PGRAPH_STATUS) & 1u) << "nv3Busy() spins on bit 0";
    }

    TEST(NV3Card, TimerCountsMemoryClockTimesMulOverDiv)
    {
        Rig r;
        r.wr(PTIMER_BASE + PTIMER_CLOCK_DIV, 8);
        r.wr(PTIMER_BASE + PTIMER_CLOCK_MUL, 3);
        const uint32_t t0 = r.rd(PTIMER_BASE + PTIMER_TIME_LOW);
        r.host.now += 1000000;
        const uint32_t t1 = r.rd(PTIMER_BASE + PTIMER_TIME_LOW);
        /* MPLL M=9 N=126 P=1 at 14.31818 MHz: 100.227 MHz * 3 / 8 = 37585222 ticks/s, 32 per tick */
        EXPECT_NEAR(1202727.0, (double) (t1 - t0), 64.0);
        EXPECT_EQ(0u, t1 & 0x1Fu);
    }

    TEST(NV3Card, TimerWakeupRoundsUpToAWholeGuestCpuCycle)
    {
        EXPECT_EQ(1u, nv3_timer_whole_ticks(0.3));
        EXPECT_EQ(1u, nv3_timer_whole_ticks(1.0));
        EXPECT_EQ(2u, nv3_timer_whole_ticks(1.01));
        EXPECT_EQ(uint32_t(INT32_MAX), nv3_timer_whole_ticks(1e12));
    }

    TEST(NV3Card, TimerAlarmRaisesInta)
    {
        Rig r;
        r.wr(PMC_BASE + PMC_INTR_EN_0, 1);
        r.wr(PTIMER_BASE + PTIMER_INTR_EN, 1);
        const uint32_t now = r.rd(PTIMER_BASE + PTIMER_TIME_LOW);
        r.wr(PTIMER_BASE + PTIMER_ALARM, now + 1000u * 32u);
        EXPECT_NEAR(26606.0, (double) r.host.scheduled, 2.0) << "1000 ticks at 37.585 MHz";
        EXPECT_FALSE(r.host.irq);

        r.host.now += r.host.scheduled;
        r.card.timerEvent();
        EXPECT_TRUE(r.host.irq);
        EXPECT_NE(0u, r.rd(PMC_BASE + PMC_INTR_0) & PMC_INTR_PTIMER);
        r.wr(PTIMER_BASE + PTIMER_INTR, 1);
        EXPECT_FALSE(r.host.irq);
    }

    TEST(NV3Card, VblankAndSoftwareInterruptsFollowIntrEn)
    {
        Rig r;
        r.driverInit();
        r.wr(PGRAPH_BASE + PGRAPH_INTR_EN, PGRAPH_INTR_VBLANK);
        r.card.vblank();
        EXPECT_NE(0u, r.rd(PMC_BASE + PMC_INTR_0) & PMC_INTR_VBLANK);
        EXPECT_FALSE(r.host.irq) << "INTR_EN_0 is 0";
        EXPECT_EQ(1u, r.rd(PGRAPH_BASE + PGRAPH_FIFO) & 1u) << "vertical blank must not stop the FIFO";

        r.wr(PMC_BASE + PMC_INTR_EN_0, 1);
        EXPECT_TRUE(r.host.irq);
        EXPECT_EQ(0u, r.rd(PMC_BASE + PMC_INTR_LINE));
        r.wr(PGRAPH_BASE + PGRAPH_INTR, PGRAPH_INTR_VBLANK);
        EXPECT_FALSE(r.host.irq);

        r.wr(PMC_BASE + PMC_INTR_0, PMC_INTR_SOFT);
        EXPECT_FALSE(r.host.irq) << "software interrupts need INTR_EN_0 bit 1";
        r.wr(PMC_BASE + PMC_INTR_EN_0, 2);
        EXPECT_TRUE(r.host.irq);
    }

    TEST(NV3Card, DisablingPfifoInPmcResetsIt)
    {
        Rig r;
        r.wr(PFIFO_BASE + PFIFO_RAMFC, 0x2200);
        r.wr(PMC_BASE + PMC_ENABLE, 0xFFFFFEFFu);
        EXPECT_EQ(0x1C00u, r.rd(PFIFO_BASE + PFIFO_RAMFC));
    }

    TEST(NV3Card, RealModeAccessPortsReachBothBars)
    {
        Rig     r;
        Ramdac &dac = r.card.ramdac();
        dac.writeLock(SR_UNLOCK_VALUE);
        dac.writeCrtc(CR_RMA, 0x01);
        const uint8_t sig[4] = { 0x65, 0xD0, 0x16, 0x2B };
        for (unsigned int i = 0; i < 4; i++)
            EXPECT_EQ(sig[i], r.card.rmaPortRead(0x3D0 + i));

        const auto put = [&](uint8_t cr38, uint32_t v) {
            dac.writeCrtc(CR_RMA, cr38);
            for (unsigned int i = 0; i < 4; i++)
                r.card.rmaPortWrite(0x3D0 + i, (uint8_t) (v >> (8 * i)));
        };
        put(0x03, PFB_BASE + PFB_CONFIG_0);
        put(0x05, 0x1234);
        EXPECT_EQ(0x1234u, r.rd(PFB_BASE + PFB_CONFIG_0));

        put(0x03, 0x01000010u);
        put(0x05, 0xA1B2C3D4u);
        EXPECT_EQ(0xD4, r.vram[0x10]);
        EXPECT_EQ(0xA1, r.vram[0x13]);
    }

    TEST(NV3Card, InstanceMemoryIsVideoMemoryWithBlocksReversed)
    {
        Rig r;
        r.card.bar1Write(RAMIN_IN_BAR1 + 0x14, 0xAABBCCDDu, 4);
        const size_t a = 0x14u ^ (r.vram.size() - 16u);
        EXPECT_EQ(0xDD, r.vram[a]);
        EXPECT_EQ(0xAA, r.vram[a + 3]);
        EXPECT_EQ(0xAABBCCDDu, r.card.bar1Read(RAMIN_IN_BAR1 + 0x14, 4));
    }

    TEST(NV3Card, PbusMirrorsConfigurationSpace)
    {
        Rig r;
        r.host.config[0] = 0xD2;
        r.host.config[1] = 0x12;
        EXPECT_EQ(0x12D2u, r.rd(PBUS_BASE + PBUS_PCI) & 0xFFFFu);
        r.wr(PBUS_BASE + PBUS_PCI + 0x10, 0xE1000000u);
        EXPECT_EQ(0xE1, r.host.config[0x13]);
    }

    TEST(NV3Card, ByteWritesToInterruptRegistersClearOnlyTheirBits)
    {
        Rig r;
        r.driverInit();
        r.card.vblank();
        r.wr(PGRAPH_BASE + PGRAPH_INVALID_EN, 0);
        r.method(0, 0, H_RECT);
        r.method(0, 0x200, 0); /* invalid method: INTR bit 0 */
        ASSERT_EQ(PGRAPH_INTR_INVALID | PGRAPH_INTR_VBLANK, r.rd(PGRAPH_BASE + PGRAPH_INTR));
        r.card.write(PGRAPH_BASE + PGRAPH_INTR + 1, 0x01, 1);
        EXPECT_EQ(PGRAPH_INTR_INVALID, r.rd(PGRAPH_BASE + PGRAPH_INTR)) << "a merged write-back would clear bit 0 too";
    }

    TEST(NV3Card, CursorPositionWriteNotifiesDisplayHost)
    {
        Rig            r;
        const unsigned before = r.host.displays;
        r.wr(PRAMDAC_BASE + PRAMDAC_CURSOR_POS, 0x00100020);
        EXPECT_EQ(before + 1, r.host.displays);
    }

} // namespace
} // namespace Nv3Test
