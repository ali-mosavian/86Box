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

#include "nv3_test_rig.h"

namespace Nv3Test {
namespace {

    TEST(NV3Ramdac, ExtendedCrtcIsLockedUntilSr06Unlocks)
    {
        Rig     r;
        Ramdac &dac = r.card.ramdac();
        EXPECT_EQ(Ramdac::NONE, dac.writeCrtc(CR_PIXEL, 1));
        EXPECT_EQ(0u, dac.depth());
        dac.writeLock(SR_UNLOCK_VALUE);
        EXPECT_EQ(1u, dac.readLock());
        EXPECT_EQ(Ramdac::DISPLAY, dac.writeCrtc(CR_PIXEL, 3));
        EXPECT_EQ(3u, dac.depth());
        dac.writeLock(0x99);
        EXPECT_EQ(0u, dac.readCrtc(CR_PIXEL, 0));
    }

    TEST(NV3Ramdac, StartAddressAndOffsetHighBits)
    {
        Rig     r;
        Ramdac &dac = r.card.ramdac();
        dac.writeLock(SR_UNLOCK_VALUE);
        dac.writeCrtc(CR_REPAINT0, 0xA5); /* offset bits 10:8 = 5, start bits 20:16 = 5 */
        dac.writeCrtc(CR_EXTRA, 0x20);    /* offset bit 11 */
        dac.writeCrtc(CR_HEXTRA, 0x60);   /* start bits 22:21 */
        EXPECT_EQ(0x650000u, dac.startHigh());
        EXPECT_EQ(0xD00u, dac.offsetHigh());
    }

    TEST(NV3Ramdac, ExtendedTimingBits)
    {
        Rig     r;
        Ramdac &dac = r.card.ramdac();
        dac.writeLock(SR_UNLOCK_VALUE);
        dac.writeCrtc(CR_HEXTRA, 0x0F);
        dac.writeCrtc(CR_EXTRA, 0x0F);
        Timing t = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12 };
        dac.extendTiming(t);
        EXPECT_EQ(257u, t.htotal);
        EXPECT_EQ(258u, t.hdend);
        EXPECT_EQ(259u, t.hbstart);
        EXPECT_EQ(260u, t.hbend);
        EXPECT_EQ(261u, t.hrstart);
        EXPECT_EQ(262u, t.hrend);
        EXPECT_EQ(1031u, t.vtotal);
        EXPECT_EQ(1032u, t.vdend);
        EXPECT_EQ(1033u, t.vbstart);
        EXPECT_EQ(1034u, t.vbend);
        EXPECT_EQ(1035u, t.vrstart);
        EXPECT_EQ(1036u, t.vrend);
    }

    TEST(NV3Ramdac, PixelClockComesFromVpllWhenSelected)
    {
        Rig r;
        r.wr(PRAMDAC_BASE + PRAMDAC_VPLL, 0x00023F09u); /* 14.31818 MHz * 63 / 9 / 4 */
        EXPECT_EQ(25175000u, r.card.ramdac().pixelClock(25175000u)) << "VPLL not selected";
        r.wr(PRAMDAC_BASE + PRAMDAC_PLL_SELECT, 0x10010100u);
        EXPECT_EQ(25056815u, r.card.ramdac().pixelClock(25175000u));
    }

    TEST(NV3Ramdac, PllSearchStaysWithinHalfAPercent)
    {
        Rig r;
        for (uint32_t hz : { 25175000u, 40000000u, 65000000u, 108000000u, 135000000u }) {
            const uint32_t c = r.card.ramdac().pllCoefficients(hz);
            const double   f = (double) r.card.ramdac().pllFrequency(c);
            EXPECT_NEAR((double) hz, f, hz * 0.005) << hz;
            const uint64_t vco = (uint64_t) f << ((c >> 16) & 7u);
            EXPECT_GE(vco, 128000000u);
            EXPECT_LE(vco, 256000000u);
        }
    }

    TEST(NV3Ramdac, CursorIsOpaqueWithBit15AndXorsWithout)
    {
        Rig     r;
        Ramdac &dac = r.card.ramdac();
        dac.writeLock(SR_UNLOCK_VALUE);
        dac.writeCrtc(CR_CURSOR0, 0);
        dac.writeCrtc(CR_CURSOR1, 0x79);                                  /* image at instance memory 0x7800, enabled */
        r.card.bar1Write(RAMIN_IN_BAR1 + 0x7800 + 64 * 1 + 0, 0x801F, 2); /* row 1, column 0: opaque blue */
        r.card.bar1Write(RAMIN_IN_BAR1 + 0x7800 + 64 * 1 + 2, 0x7C00, 2); /* column 1: XOR red */
        r.wr(PRAMDAC_BASE + PRAMDAC_CURSOR_POS, (9u << 16) | 4u);

        uint8_t line[4 * 16];
        memset(line, 0x11, sizeof(line));
        dac.drawCursorLine(line, 10, 16, 4);
        EXPECT_EQ(0xFF, line[4 * 4 + 0]);
        EXPECT_EQ(0x00, line[4 * 4 + 1]);
        EXPECT_EQ(0x00, line[4 * 4 + 2]);
        EXPECT_EQ(0x11, line[4 * 5 + 0]);
        EXPECT_EQ(0xEE, line[4 * 5 + 2]);
        EXPECT_EQ(0x11, line[4 * 6 + 2]) << "transparent";

        memset(line, 0x11, sizeof(line));
        dac.drawCursorLine(line, 9, 16, 4);
        EXPECT_EQ(0x11, line[4 * 4 + 0]) << "row 0 is empty";
    }

} // namespace
} // namespace Nv3Test
