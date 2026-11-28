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

/* A RIVA 128 on a fake host, initialised the way the NVIDIA-written XFree86 driver (riva_hw.c LoadStateExt)
 * does it. */

#ifndef DOSBOX_NV3_TEST_RIG_H
#define DOSBOX_NV3_TEST_RIG_H

#include <string.h>

#include <vector>

#include "../../src/video/nv3/nv3_card.h"

namespace Nv3Test {

using namespace Nv3;

class FakeHost : public Host {
public:
    unsigned int         displays = 0;
    void                 displayChanged() override { displays++; }
    uint64_t             now         = 0;
    bool                 irq         = false;
    uint64_t             scheduled   = 0;
    unsigned int         deferrals   = 0;
    uint8_t              config[256] = {};
    std::vector<uint8_t> system      = std::vector<uint8_t>(0x10000, 0);
    std::vector<std::pair<uint32_t, uint32_t>> system_block_reads;

    void setInterrupt(bool asserted) override
    {
        irq = asserted;
    }
    uint64_t nanoseconds() override
    {
        return now;
    }
    uint32_t configRead(uint8_t reg, unsigned int size) override
    {
        uint32_t v = 0;
        for (unsigned int i = 0; i < size; i++)
            v |= (uint32_t) config[(reg + i) & 0xFFu] << (8 * i);
        return v;
    }
    void configWrite(uint8_t reg, unsigned int size, uint32_t value) override
    {
        for (unsigned int i = 0; i < size; i++)
            config[(reg + i) & 0xFFu] = (uint8_t) (value >> (8 * i));
    }
    uint8_t systemRead(uint32_t addr) override
    {
        return addr < system.size() ? system[addr] : 0xFF;
    }
    void systemReadBlock(uint32_t addr, uint8_t *dest, uint32_t bytes) override
    {
        system_block_reads.emplace_back(addr, bytes);
        Host::systemReadBlock(addr, dest, bytes);
    }
    void systemWrite(uint32_t addr, uint8_t value) override
    {
        if (addr < system.size())
            system[addr] = value;
    }
    void scheduleTimer(uint64_t ns) override
    {
        scheduled = ns;
    }
    void drawingDeferred() override
    {
        deferrals++;
    }
};

/* RAMHT handles the driver binds, and a few more for the classes it does not use */
const uint32_t H_ROP     = 0x80000000u;
const uint32_t H_CLIP    = 0x80000001u;
const uint32_t H_PATTERN = 0x80000002u;
const uint32_t H_BLIT    = 0x80000011u;
const uint32_t H_RECT    = 0x80000020u;
const uint32_t H_D3D     = 0x80000021u;
const uint32_t H_LIN     = 0x80000016u;

const uint32_t PITCH = 1024;

struct Rig {
    FakeHost             host;
    std::vector<uint8_t> vram;
    Card                 card;

    explicit Rig(bool zx = false, uint32_t size = 4u << 20,
                 Gfx3D::RendererFactory make_renderer = Gfx3D::RendererFactoryFor(Gfx3D::Backend::Software),
                 bool timed_engine = false)
        : vram(size, 0)
        , card(host, std::move(make_renderer), timed_engine)
    {
        card.configure(zx, vram.data(), size);
        card.reset();
    }

    uint32_t rd(uint32_t off)
    {
        return card.read(off, 4);
    }
    void wr(uint32_t off, uint32_t v)
    {
        card.write(off, v, 4);
    }
    void ramin(uint32_t off, uint32_t v)
    {
        card.bar1Write(RAMIN_IN_BAR1 + off, v, 4);
    }
    uint32_t ramin(uint32_t off)
    {
        return card.bar1Read(RAMIN_IN_BAR1 + off, 4);
    }
    /* a RAMHT entry (4 KB table at 0) and the object's first instance word */
    void object(uint32_t handle, uint32_t cls, uint32_t inst, uint32_t word0, uint32_t word1 = 0)
    {
        const uint32_t hash = (handle ^ (handle >> 8) ^ (handle >> 16) ^ (handle >> 24)) & 0xFFu;
        ramin(hash * 16u, handle);
        ramin(hash * 16u + 4u, CTX_ENGINE | (cls << 16) | inst);
        ramin(inst << 4, word0);
        ramin((inst << 4) + 4u, word1);
    }
    /* a DMA object over video memory, base and size multiples of 4 KB */
    void dmaObject(uint32_t inst, uint32_t base, uint32_t size)
    {
        ramin(inst << 4, 0x00010000u);
        ramin((inst << 4) + 4u, size - 1u);
        for (uint32_t i = 0; i < size / 4096u; i++)
            ramin((inst << 4) + 8u + 4u * i, (base + 4096u * i) | 3u);
    }
    void method(unsigned int subc, uint32_t mthd, uint32_t data)
    {
        wr(USER_BASE + subc * 0x2000u + mthd, data);
    }
    uint32_t freeCount()
    {
        return card.read(USER_BASE + 0x10, 2);
    }

    /** riva_hw.c LoadStateExt, NV3 path, with every surface at offset 0. format 1/2/3: 8/16/32 bpp. */
    void driverInit(unsigned int format = 1)
    {
        wr(PMC_BASE + PMC_INTR_EN_0, 0);
        wr(PMC_BASE + PMC_ENABLE, 0xFFFF00FFu);
        wr(PMC_BASE + PMC_ENABLE, 0xFFFFFFFFu);

        wr(PTIMER_BASE + PTIMER_CLOCK_DIV, 8);
        wr(PTIMER_BASE + PTIMER_CLOCK_MUL, 3);
        wr(PTIMER_BASE + PTIMER_INTR_EN, 0);
        wr(PTIMER_BASE + PTIMER_INTR, 0xFFFFFFFFu);

        wr(PFB_BASE + PFB_CONFIG_0, (PITCH / 32u) | (format << 8) | 0x1000u);

        const uint32_t f = PFIFO_BASE;
        wr(f + PFIFO_CACHES, 0);
        wr(f + PFIFO_CACHE1_PUSH0, 0);
        wr(f + PFIFO_CACHE1_PULL0, 0);
        wr(f + PFIFO_CACHE1_PULL1, 0);
        wr(f + PFIFO_CACHE1_PUSH1, 0);
        wr(f + PFIFO_RAMHT, 0);
        wr(f + PFIFO_RAMRO, 0x2000);
        wr(f + PFIFO_RAMFC, 0x2200);
        wr(f + PFIFO_CACHE1_PUT, 0);
        wr(f + PFIFO_CACHE1_GET, 0);
        wr(f + PFIFO_RUNOUT_PUT, 0);
        wr(f + PFIFO_RUNOUT_GET, 0);
        wr(f + PFIFO_RUNOUT_STATUS, 0);
        for (uint32_t i = 0; i < 8; i++)
            wr(f + PFIFO_CACHE1_CTX + 0x10u * i, 0);
        wr(f + PFIFO_INTR_EN_0, 0);
        wr(f + PFIFO_INTR_0, 0xFFFFFFFFu);
        wr(f + PFIFO_CACHE1_PUSH0, 1);
        wr(f + PFIFO_CACHE1_PULL0, 1);
        wr(f + PFIFO_CACHES, 1);

        const uint32_t g = PGRAPH_BASE;
        wr(g + PGRAPH_DEBUG_0, 0x1230001Fu);
        wr(g + PGRAPH_DEBUG_1, 0x10113000u);
        wr(g + PGRAPH_DEBUG_2, 0x1131F101u);
        wr(g + PGRAPH_DEBUG_3, 0x0100F531u);
        wr(g + PGRAPH_CTX_SWITCH, 0);
        wr(g + PGRAPH_CTX_USER, 0);
        for (uint32_t i = 0; i < 8; i++)
            wr(g + PGRAPH_CTX_CACHE + 4u * i, 0);
        wr(g + PGRAPH_CLIPRECT_CTRL, 0);
        wr(g + PGRAPH_DMA_INTR, 0xFFFFFFFFu);
        wr(g + PGRAPH_DMA_CONTINUE, 1);
        wr(g + PGRAPH_CTX_SWITCH_B, 0);
        wr(g + PGRAPH_CTX_SWITCH_I, 0);
        wr(g + PGRAPH_PLANE, 0xFFFFFFFFu);
        wr(g + PGRAPH_BETA, 0);
        wr(g + PGRAPH_VALID, 0);
        wr(g + PGRAPH_SRC_CANVAS_MIN, 0);
        wr(g + PGRAPH_SRC_CANVAS_MAX, 0xFFFFFFFFu);
        wr(g + PGRAPH_DST_CANVAS_MIN, 0);
        wr(g + PGRAPH_DST_CANVAS_MAX, 0xFFFFFFFFu);
        wr(g + PGRAPH_CTX_CONTROL, 0x10010002u);
        wr(g + PGRAPH_INTR_EN, 0);
        wr(g + PGRAPH_INVALID_EN, 0);
        wr(g + PGRAPH_INTR, 0xFFFFFFFFu);
        wr(g + PGRAPH_INVALID, 0xFFFFFFFFu);
        wr(g + PGRAPH_DMA_INTR, 0xFFFFFFFFu);
        wr(g + PGRAPH_FIFO, 1);
        wr(g + PGRAPH_SURF_FORMAT, 0x1111u * format);
        for (uint32_t i = 0; i < 4; i++) {
            wr(g + PGRAPH_SURF_OFFSET + 4u * i, 0);
            wr(g + PGRAPH_SURF_PITCH + 4u * i, PITCH);
        }

        /* objects: SRCCOPY to surface 0; colour format Y8 at 8 bpp, X8R8G8B8 above */
        const uint32_t cfmt = format == 1 ? 3u : 1u;
        object(H_ROP, CLASS_ROP, 0x341, 0);
        object(H_CLIP, CLASS_CLIP, 0x342, 0);
        object(H_PATTERN, CLASS_PATTERN, 0x343, 0);
        object(H_BLIT, CLASS_BLIT, 0x345, 0x17100000u | cfmt);
        object(H_LIN, CLASS_LIN, 0x34C, 0x17100000u | cfmt);
        object(H_RECT, CLASS_RECT, 0x350, 0x17100000u | cfmt);
        object(H_D3D, CLASS_D3D0, 0x352, 0x17100000u, 0x360);
    }

    uint8_t &px8(unsigned int x, unsigned int y)
    {
        return vram[y * PITCH + x];
    }
    uint16_t px16(unsigned int x, unsigned int y) const
    {
        const size_t a = y * PITCH + 2u * x;
        return (uint16_t) (vram[a] | vram[a + 1] << 8);
    }
};

} // namespace Nv3Test

#endif
