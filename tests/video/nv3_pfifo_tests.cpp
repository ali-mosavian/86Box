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

    TEST(NV3Pfifo, GrayCodePointersVisitEveryEntryOnce)
    {
        for (unsigned int bits = 5; bits <= 7; bits++) {
            const unsigned int n = 1u << bits;
            uint32_t           p = 0;
            std::vector<bool>  seen(n, false);
            for (unsigned int i = 0; i < n; i++) {
                EXPECT_EQ(4u * i, Pfifo::grayToLinear(p, bits));
                EXPECT_FALSE(seen[p >> 2]);
                seen[p >> 2]          = true;
                const uint32_t next   = Pfifo::grayNext(p, bits);
                const uint32_t change = (next ^ p) >> 2;
                EXPECT_EQ(0u, change & (change - 1u)) << "one bit changes per step";
                p = next;
            }
            EXPECT_EQ(0u, p);
        }
    }

    TEST(NV3Pfifo, ZxCache1KeepsDriverGetPhaseAndWrapsEntryWindow)
    {
        Rig r(true, 8u << 20);
        r.driverInit();
        const uint32_t get   = PFIFO_BASE + PFIFO_CACHE1_GET;
        const uint32_t put   = PFIFO_BASE + PFIFO_CACHE1_PUT;
        const uint32_t entry = PFIFO_BASE + PFIFO_CACHE1_ENT_ZX;
        r.wr(PFIFO_BASE + PFIFO_CACHE1_PULL0, 0);
        r.wr(get, 0x180);
        r.wr(put, 0x180);
        EXPECT_EQ(0x180u, r.rd(get));
        EXPECT_EQ(0x180u, r.rd(put));
        r.wr(PGRAPH_BASE + PGRAPH_FIFO, 0);
        r.wr(PFIFO_BASE + PFIFO_CACHE1_PULL0, 1);
        r.method(0, 0, H_RECT);
        EXPECT_EQ(0x184u, r.rd(put));
        EXPECT_EQ(H_RECT, r.rd(entry + 4));
        EXPECT_EQ(0u, r.rd(entry + 0x104));
        r.wr(PGRAPH_BASE + PGRAPH_FIFO, 1);
        EXPECT_EQ(0x184u, r.rd(get)) << "PFIFO INTR=" << r.rd(PFIFO_BASE + PFIFO_INTR_0)
                                     << " PULL0=" << r.rd(PFIFO_BASE + PFIFO_CACHE1_PULL0)
                                     << " PGRAPH INTR=" << r.rd(PGRAPH_BASE + PGRAPH_INTR)
                                     << " CTX_CONTROL=" << r.rd(PGRAPH_BASE + PGRAPH_CTX_CONTROL);
        EXPECT_EQ(0xfcu, r.freeCount());
    }

    TEST(NV3Pfifo, FreeCountShrinksWhilePgraphHoldsTheFifo)
    {
        Rig r;
        r.driverInit();
        r.method(0, 0, H_RECT);
        r.wr(PGRAPH_BASE + PGRAPH_FIFO, 0);
        for (unsigned int i = 0; i < 3; i++)
            r.method(0, 0x304, i);
        EXPECT_EQ(0x7Cu - 12u, r.freeCount());
        r.wr(PGRAPH_BASE + PGRAPH_FIFO, 1);
        EXPECT_EQ(0x7Cu, r.freeCount());
        EXPECT_EQ(2u, r.rd(PGRAPH_BASE + PGRAPH_MISC32_0));
    }

    TEST(NV3Pfifo, UnknownHandleStopsThePullerUntilSoftwareResolvesIt)
    {
        Rig r;
        r.driverInit();
        r.wr(PFIFO_BASE + PFIFO_INTR_EN_0, PFIFO_INTR_CACHE_ERROR);
        r.method(0, 0, 0x12345678u);
        EXPECT_NE(0u, r.rd(PFIFO_BASE + PFIFO_INTR_0) & PFIFO_INTR_CACHE_ERROR);
        EXPECT_NE(0u, r.rd(PFIFO_BASE + PFIFO_CACHE1_PULL0) & PFIFO_PULL0_HASH_FAIL);
        EXPECT_NE(0u, r.rd(PMC_BASE + PMC_INTR_0) & PMC_INTR_PFIFO);
        r.method(0, 0x304, 5);
        EXPECT_EQ(0x7Cu - 8u, r.freeCount()) << "the bind and the method wait in CACHE1";

        r.object(0x12345678u, CLASS_RECT, 0x370, 0x17100003u);
        r.wr(PFIFO_BASE + PFIFO_INTR_0, PFIFO_INTR_CACHE_ERROR);
        EXPECT_EQ(0x7Cu, r.freeCount());
        EXPECT_EQ(5u, r.rd(PGRAPH_BASE + PGRAPH_MISC32_0));
    }

    TEST(NV3Pfifo, PartialUserWriteIsLoggedInRunout)
    {
        Rig r;
        r.driverInit();
        r.card.write(USER_BASE + 0x304, 0x12, 1);
        EXPECT_NE(0u, r.rd(PFIFO_BASE + PFIFO_INTR_0) & PFIFO_INTR_RUNOUT);
        EXPECT_EQ(8u, r.rd(PFIFO_BASE + PFIFO_RUNOUT_PUT));
        const uint32_t w = r.ramin(0x2000);
        EXPECT_EQ(0x304u, w & 0x7FFFFFu);
        EXPECT_EQ(0xEu, (w >> 24) & 0xFu) << "inverted byte enables of a byte write to lane 0";
        EXPECT_EQ(0u, r.freeCount()) << "the cache stays closed while RAMRO holds entries";
        r.wr(PFIFO_BASE + PFIFO_RUNOUT_GET, 8);
        EXPECT_EQ(0x7Cu, r.freeCount());
    }

    TEST(NV3Pfifo, ChannelSwitchSavesContextsToRamfc)
    {
        Rig r;
        r.driverInit();
        r.method(2, 0, H_RECT);
        /* channel 1 has nothing bound, so its method is a software method */
        r.wr(USER_BASE + 0x10000u + 2u * 0x2000u + 0x304, 1);
        EXPECT_EQ(1u, r.rd(PFIFO_BASE + PFIFO_DEVICE) & 0x7Fu);
        EXPECT_EQ((CTX_ENGINE | CLASS_RECT << 16 | 0x350u), r.ramin(0x2200 + 2 * 4));
        EXPECT_NE(0u, r.rd(PFIFO_BASE + PFIFO_CACHE1_PULL0) & PFIFO_PULL0_SOFTWARE);
    }

    TEST(NV3Pfifo, DmaPushBufferFetchesPacketsWithoutCpuPushAccess)
    {
        Rig r(true, 8u << 20);
        r.driverInit();
        r.method(2, 0, H_RECT);
        const uint32_t f = PFIFO_BASE;
        r.wr(f + PFIFO_CACHE1_PUSH0, 0);
        r.wr(f + PFIFO_INTR_EN_0, PFIFO_INTR_DMA_PUSHER | PFIFO_INTR_DMA_PTE);
        r.wr(PMC_BASE + PMC_INTR_EN_0, 1);
        const uint32_t words[] = { (1u << 18) | 0x4304, 0x5a, (2u << 18) | 0x4400,
                                   (2u << 16) | 3, (1u << 16) | 2 };
        for (unsigned int i = 0; i < sizeof(words) / sizeof(words[0]); i++)
            for (unsigned int b = 0; b < 4; b++)
                r.host.system[0x4180 + 4 * i + b] = uint8_t(words[i] >> (8 * b));
        r.ramin(0x9888, 0x4001);
        r.wr(f + PFIFO_CACHE1_PT_INST, 0x9888);
        r.wr(f + PFIFO_CACHE1_TLB_TAG, 0xffffffff);
        r.wr(f + PFIFO_CACHE1_TLB_PTE, 1);
        r.wr(f + PFIFO_CACHE1_DMA_TGT, 2);
        r.wr(f + PFIFO_CACHE1_DMA_ST, 0);
        r.wr(f + PFIFO_CACHE1_DMA_GET, 0x180);
        r.wr(f + PFIFO_CACHE1_DMA_COUNT, sizeof(words));
        r.wr(f + PFIFO_CACHE1_DMA_CTRL, 1);
        EXPECT_EQ(0x194u, r.rd(f + PFIFO_CACHE1_DMA_GET));
        EXPECT_EQ(0u, r.rd(f + PFIFO_CACHE1_DMA_COUNT));
        EXPECT_EQ(0u, r.rd(f + PFIFO_CACHE1_DMA_CTRL) & 1u);
        EXPECT_EQ(PFIFO_INTR_DMA_PUSHER, r.rd(f + PFIFO_INTR_0));
        EXPECT_TRUE(r.host.irq);
        ASSERT_EQ(5u, r.host.system_block_reads.size());
        for (uint32_t i = 0; i < r.host.system_block_reads.size(); i++)
            EXPECT_EQ(std::make_pair(0x4180u + 4 * i, 4u), r.host.system_block_reads[i]);
        EXPECT_EQ(0x5a, r.px8(3, 2));
        EXPECT_EQ(0x5a, r.px8(4, 2));
        EXPECT_EQ(0, r.px8(5, 2));
    }

    TEST(NV3Pfifo, DmaPageFaultPreservesThePositionForRetry)
    {
        Rig r;
        r.driverInit();
        const uint32_t f = PFIFO_BASE;
        r.wr(f + PFIFO_CACHE1_PT_INST, 0x9888);
        r.wr(f + PFIFO_CACHE1_TLB_TAG, 0xffffffff);
        r.wr(f + PFIFO_CACHE1_DMA_TGT, 2);
        r.wr(f + PFIFO_CACHE1_DMA_GET, 0x180);
        r.wr(f + PFIFO_CACHE1_DMA_COUNT, 4);
        r.wr(f + PFIFO_CACHE1_DMA_CTRL, 1);
        EXPECT_EQ(PFIFO_INTR_DMA_PTE, r.rd(f + PFIFO_INTR_0));
        EXPECT_EQ(0x180u, r.rd(f + PFIFO_CACHE1_DMA_GET));
        EXPECT_EQ(4u, r.rd(f + PFIFO_CACHE1_DMA_COUNT));

        r.ramin(0x9888, 0x4001);
        r.wr(f + PFIFO_INTR_0, PFIFO_INTR_DMA_PTE);
        EXPECT_EQ(PFIFO_INTR_DMA_PUSHER, r.rd(f + PFIFO_INTR_0));
        EXPECT_EQ(0x184u, r.rd(f + PFIFO_CACHE1_DMA_GET));
        EXPECT_EQ(0u, r.rd(f + PFIFO_CACHE1_DMA_COUNT));
    }

    TEST(NV3Pfifo, DmaPageTableInstanceDoesNotCorruptCacheStatus)
    {
        Rig            r;
        const uint32_t before = r.rd(PFIFO_BASE + PFIFO_CACHE1_STATUS);
        r.wr(PFIFO_BASE + PFIFO_CACHE1_PT_INST, 1);
        EXPECT_EQ(before, r.rd(PFIFO_BASE + PFIFO_CACHE1_STATUS));
        EXPECT_EQ(1u, r.rd(PFIFO_BASE + PFIFO_CACHE1_PT_INST));
    }

    TEST(NV3Pfifo, Cache0RecoveryKeepsMethodStateWhenCache1Resumes)
    {
        Rig r;
        r.driverInit();
        const uint32_t context = CTX_ENGINE | (CLASS_M2MF << 16) | 0x500;
        r.ramin(0x5000, 0);
        r.wr(PFIFO_BASE + PFIFO_CACHE1_CTX + 7 * 0x10, context);
        r.wr(PFIFO_BASE + PFIFO_CACHE0_CTX, context);
        r.wr(PFIFO_BASE + PFIFO_CACHE0_ADDR, 0xe30c);
        r.wr(PFIFO_BASE + PFIFO_CACHE0_DATA, 0x6414);
        r.wr(PFIFO_BASE + PFIFO_CACHE0_PUT, 4);
        r.wr(PFIFO_BASE + PFIFO_CACHE0_PULL0, 1);
        EXPECT_EQ(1u, r.rd(PGRAPH_BASE + PGRAPH_VALID) & 0xff);
        r.method(7, 0x310, 0x14);
        EXPECT_EQ(3u, r.rd(PGRAPH_BASE + PGRAPH_VALID) & 0xff);
    }

} // namespace
} // namespace Nv3Test
