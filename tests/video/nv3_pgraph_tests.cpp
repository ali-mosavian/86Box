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

#include "gfx3d_deferring_renderer.h"
#include "nv3_test_rig.h"

namespace Nv3Test {
namespace {

    uint32_t Float(float f)
    {
        uint32_t u;
        memcpy(&u, &f, sizeof(u));
        return u;
    }

    void Rect(Rig &r, unsigned int subc, int x, int y, unsigned int w, unsigned int h)
    {
        r.method(subc, 0x400, (uint32_t) (y & 0xFFFF) << 16 | (uint32_t) (x & 0xFFFF));
        r.method(subc, 0x404, h << 16 | w);
    }

    TEST(NV3Pgraph, RopEvaluatesAllTruthTablesAcrossThePixel)
    {
        // The eight input combinations repeat across the full 32-bit pixel.
        for (unsigned int rop = 0; rop < 256; rop++)
            EXPECT_EQ(rop * 0x01010101u, Pgraph::doRop((uint8_t) rop, 0xaaaaaaaau,
                                                       0xccccccccu, 0xf0f0f0f0u)) << rop;
    }

    TEST(NV3Pgraph, RectFillsThroughTheFifo)
    {
        Rig r;
        r.driverInit();
        r.method(0, 0, H_RECT);
        r.method(0, 0x304, 0x5A);
        Rect(r, 0, 2, 1, 3, 2);
        for (unsigned int y = 0; y < 4; y++)
            for (unsigned int x = 0; x < 7; x++)
                EXPECT_EQ((x >= 2 && x < 5 && y >= 1 && y < 3) ? 0x5A : 0, r.px8(x, y)) << x << "," << y;
    }

    TEST(NV3Pgraph, UserClipLimitsDrawing)
    {
        Rig r;
        r.driverInit();
        r.object(0x80000030u, CLASS_RECT, 0x354, 0x17108003u); /* bit 15: user clip */
        r.method(1, 0, H_CLIP);
        r.method(1, 0x300, 0);
        r.method(1, 0x304, 10u << 16 | 4u);
        r.method(0, 0, 0x80000030u);
        r.method(0, 0x304, 0x77);
        Rect(r, 0, 0, 0, 8, 1);
        EXPECT_EQ(0x77, r.px8(3, 0));
        EXPECT_EQ(0, r.px8(4, 0));
    }

    TEST(NV3Pgraph, LinDrawsWithoutItsLastPixel)
    {
        Rig r;
        r.driverInit();
        r.method(0, 0, H_LIN);
        r.method(0, 0x304, 0x33);
        r.method(0, 0x400, 0u << 16 | 1u);
        r.method(0, 0x404, 0u << 16 | 5u);
        for (unsigned int x = 0; x < 7; x++)
            EXPECT_EQ((x >= 1 && x < 5) ? 0x33 : 0, r.px8(x, 0)) << x;
    }

    TEST(NV3Pgraph, BlitCopiesARectangle)
    {
        Rig r;
        r.driverInit();
        for (unsigned int i = 0; i < 4; i++)
            r.px8(i, 0) = (uint8_t) (0x10 + i);
        r.method(0, 0, H_BLIT);
        r.method(0, 0x300, 0);
        r.method(0, 0x304, 2u << 16 | 1u);
        r.method(0, 0x308, 1u << 16 | 4u);
        for (unsigned int i = 0; i < 4; i++)
            EXPECT_EQ(0x10 + i, r.px8(1 + i, 2));
    }

    TEST(NV3Pgraph, Rgb555CopyPreservesOverlappingSourceRows)
    {
        for (const uint32_t high_bit : {0u, 0x8000u}) {
            SCOPED_TRACE(high_bit);
            Rig r;
            r.driverInit(2);
            r.object(H_BLIT, CLASS_BLIT, 0x345, 0x17100000u | ((high_bit >> 15) << 9));
            for (uint32_t y = 0; y < 3; y++)
                for (uint32_t x = 0; x < 4; x++)
                    r.card.vram().write16(y * PITCH + 2 * x, (uint16_t) ((0x8000u ^ high_bit) | (y * 16 + x)));
            r.method(0, 0, H_BLIT);
            r.method(0, 0x300, 0);
            r.method(0, 0x304, 1u << 16 | 1u);
            r.method(0, 0x308, 3u << 16 | 4u);
            for (uint32_t y = 0; y < 3; y++)
                for (uint32_t x = 0; x < 4; x++)
                    EXPECT_EQ(high_bit | (y * 16 + x), r.px16(x + 1, y + 1));
        }
    }

    TEST(NV3Pgraph, InvalidMethodTrapsAndHoldsTheFifo)
    {
        Rig r;
        r.driverInit();
        r.method(0, 0, H_RECT);
        r.method(0, 0x200, 0xABCD);
        EXPECT_NE(0u, r.rd(PGRAPH_BASE + PGRAPH_INTR) & PGRAPH_INTR_INVALID);
        EXPECT_NE(0u, r.rd(PGRAPH_BASE + PGRAPH_INVALID) & PGRAPH_INVALID_METHOD);
        EXPECT_EQ(0x00070200u, r.rd(PGRAPH_BASE + PGRAPH_TRAPPED_ADDR));
        EXPECT_EQ(0xABCDu, r.rd(PGRAPH_BASE + PGRAPH_TRAPPED_DATA));
        EXPECT_EQ(0u, r.rd(PGRAPH_BASE + PGRAPH_FIFO) & 1u);

        r.method(0, 0x304, 9);
        EXPECT_EQ(0x78u, r.freeCount()) << "the puller waits for the resource manager";
        r.wr(PGRAPH_BASE + PGRAPH_INTR, 0xFFFFFFFFu);
        r.wr(PGRAPH_BASE + PGRAPH_INVALID, 0xFFFFFFFFu);
        r.wr(PGRAPH_BASE + PGRAPH_FIFO, 1);
        EXPECT_EQ(0x7Cu, r.freeCount());
        EXPECT_EQ(9u, r.rd(PGRAPH_BASE + PGRAPH_MISC32_0));
    }

    TEST(NV3Pgraph, NotifyWritesTheNotifierAndRaisesOnRequest)
    {
        Rig r;
        r.driverInit();
        r.dmaObject(0x380, 0x200000, 4096);
        r.object(0x80000031u, CLASS_RECT, 0x356, 0x17100003u, 0x380u << 16);
        memset(&r.vram[0x200000], 0xFF, 0x20);
        r.host.now = 5000000;
        r.method(0, 0, 0x80000031u);
        r.method(0, 0x104, 0);
        r.method(0, 0x304, 0x11);
        const uint64_t t = r.card.timerValue();
        uint64_t       stamp;
        memcpy(&stamp, &r.vram[0x200000], 8);
        EXPECT_EQ(t, stamp);
        for (unsigned int i = 8; i < 16; i++)
            EXPECT_EQ(0, r.vram[0x200000 + i]) << "status 0: done";
        EXPECT_EQ(0u, r.rd(PGRAPH_BASE + PGRAPH_INTR) & PGRAPH_INTR_NOTIFY);

        r.method(0, 0x104, 1);
        r.method(0, 0x304, 0x12);
        EXPECT_NE(0u, r.rd(PGRAPH_BASE + PGRAPH_INTR) & PGRAPH_INTR_NOTIFY);
    }

    TEST(NV3Pgraph, TimedFillHoldsTheFifoAndDelaysItsNotifier)
    {
        Rig r(false, 4u << 20, Gfx3D::RendererFactoryFor(Gfx3D::Backend::Software), true);
        r.driverInit();
        r.dmaObject(0x380, 0x200000, 4096);
        r.object(0x80000031u, CLASS_RECT, 0x356, 0x17100003u, 0x380u << 16);
        memset(&r.vram[0x200000], 0xff, 16);
        r.method(0, 0, 0x80000031u);
        r.method(0, 0x304, 0x5a);
        r.method(0, 0x400, 0);
        r.method(0, 0x104, 0);
        r.method(0, 0x404, (100u << 16) | 100u);
        EXPECT_EQ(100000u, r.host.scheduled);
        EXPECT_EQ(0x101u, r.rd(PGRAPH_BASE + PGRAPH_STATUS));

        const uint32_t free = r.freeCount();
        r.method(0, 0x304, 0x5b);
        EXPECT_EQ(free - 4u, r.freeCount());
        r.host.now = 99999;
        r.card.timerEvent();
        EXPECT_EQ(1u, r.host.scheduled);
        EXPECT_EQ(0xff, r.vram[0x20000f]);
        EXPECT_EQ(0x5au, r.rd(PGRAPH_BASE + PGRAPH_MISC32_0));

        r.host.now++;
        r.card.timerEvent();
        EXPECT_EQ(0u, r.rd(PGRAPH_BASE + PGRAPH_STATUS));
        EXPECT_EQ(0, r.vram[0x20000f]);
        EXPECT_EQ(0x5bu, r.rd(PGRAPH_BASE + PGRAPH_MISC32_0));
        EXPECT_EQ(free, r.freeCount());
        EXPECT_EQ(0u, r.host.scheduled);
    }

    TEST(NV3Pgraph, PtTimerAlarmCanFireWhileAnEngineCompletionIsPending)
    {
        Rig r(false, 4u << 20, Gfx3D::RendererFactoryFor(Gfx3D::Backend::Software), true);
        r.driverInit();
        r.wr(PMC_BASE + PMC_INTR_EN_0, 1);
        r.wr(PTIMER_BASE + PTIMER_INTR_EN, 1);
        r.wr(PTIMER_BASE + PTIMER_ALARM, 32000);
        const uint64_t alarm = r.host.scheduled;
        r.method(0, 0, H_RECT);
        r.method(0, 0x304, 0x5a);
        Rect(r, 0, 0, 0, 100, 100);

        ASSERT_LT(alarm, 100000u);
        EXPECT_EQ(alarm, r.host.scheduled);
        r.host.now = alarm;
        r.card.timerEvent();
        EXPECT_NE(0u, r.rd(PMC_BASE + PMC_INTR_0) & PMC_INTR_PTIMER);
        EXPECT_EQ(PGRAPH_STATUS_BUSY, r.rd(PGRAPH_BASE + PGRAPH_STATUS));
        EXPECT_EQ(100000u - alarm, r.host.scheduled);
        r.host.now = 100000;
        r.card.timerEvent();
        EXPECT_EQ(0u, r.rd(PGRAPH_BASE + PGRAPH_STATUS));
        EXPECT_NE(0u, r.rd(PMC_BASE + PMC_INTR_0) & PMC_INTR_PTIMER);
    }

    TEST(NV3Pgraph, TimedFillResetCancelsItsNotifierAndWakeup)
    {
        Rig r(false, 4u << 20, Gfx3D::RendererFactoryFor(Gfx3D::Backend::Software), true);
        r.driverInit();
        r.dmaObject(0x380, 0x200000, 4096);
        r.object(0x80000031u, CLASS_RECT, 0x356, 0x17100003u, 0x380u << 16);
        r.vram[0x20000f] = 0xff;
        r.method(0, 0, 0x80000031u);
        r.method(0, 0x304, 0x5a);
        r.method(0, 0x400, 0);
        r.method(0, 0x104, 1);
        r.method(0, 0x404, (100u << 16) | 100u);
        ASSERT_NE(0u, r.host.scheduled);
        r.wr(PMC_BASE + PMC_ENABLE, 0xffffffffu & ~PMC_ENABLE_PGRAPH);
        EXPECT_EQ(0u, r.host.scheduled);
        r.host.now = 100000;
        r.card.timerEvent();
        EXPECT_EQ(0, r.rd(PGRAPH_BASE + PGRAPH_STATUS));
        EXPECT_EQ(0xff, r.vram[0x20000f]);
        EXPECT_EQ(0u, r.rd(PGRAPH_BASE + PGRAPH_INTR) & PGRAPH_INTR_NOTIFY);
    }

    TEST(NV3Pgraph, NotifierUsesTranslatedPagesAndLatchesTheLimitFault)
    {
        Rig r;
        r.driverInit();
        r.ramin(0x3800, 0x02010ff8u);
        r.ramin(0x3804, 11);
        r.ramin(0x3808, 0x4003u);
        r.ramin(0x380c, 0x6003u);
        r.object(0x80000031u, CLASS_RECT, 0x356, 0x17100003u, 0x380u << 16);
        memset(r.host.system.data() + 0x4ff8, 0xff, 16);
        memset(r.host.system.data() + 0x6000, 0xff, 8);
        r.host.now = 5000000;

        r.method(0, 0, 0x80000031u);
        r.method(0, 0x104, 0);
        r.method(0, 0x304, 0x11);

        const uint64_t stamp = r.card.timerValue();
        for (unsigned int i = 0; i < 8; i++) {
            EXPECT_EQ(uint8_t(stamp >> (8 * i)), r.host.system[0x4ff8 + i]);
            EXPECT_EQ(0xff, r.host.system[0x5000 + i]);
            EXPECT_EQ(i < 4 ? 0 : 0xff, r.host.system[0x6000 + i]);
        }
        EXPECT_NE(0u, r.rd(PGRAPH_BASE + PGRAPH_DMA_INTR) & (1u << 12));
    }

    void SetupD3DTriangle(Rig &r, uint32_t fog_color, bool zeta = false)
    {
        r.driverInit(2);
        if (zeta)
            r.object(H_D3D, CLASS_D3D0, 0x352, 0x17101000u, 0x360);
        /* 1x1 white ARGB1555 texture at 0x100000 */
        r.dmaObject(0x360, 0x100000, 4096);
        r.vram[0x100000] = 0xFF;
        r.vram[0x100001] = 0xFF;
        r.method(0, 0, H_D3D);
        r.method(0, 0x304, 0);           /* texture offset */
        r.method(0, 0x308, 0);           /* ARGB1555, 1x1 */
        r.method(0, 0x30C, 0);           /* filter */
        r.method(0, 0x310, fog_color);   /* fog colour */
        r.method(0, 0x314, 0x04081000u); /* cull none, z always, colour always written */
        r.method(0, 0x318, 0x800);       /* alpha test always */
    }

    /* A red triangle (2,2) (30,2) (2,30) into a 16 bpp surface. */
    void DrawD3DVertices(Rig &r, uint8_t fog, float uv, uint32_t color = 0xffff0000u, float z = 0.5f,
                         float reciprocal_w = 1.0f)
    {
        const float xy[3][2] = {
            { 2,  2  },
            { 30, 2  },
            { 2,  30 }
        };
        for (uint32_t v = 0; v < 3; v++) {
            const uint32_t m = 0x1000 + 0x20 * v;
            r.method(0, m + 0x00, (uint32_t(fog) << 24) | (v == 2 ? 0x102u : v)); /* vertex 2 closes triangle 2,0,1 */
            r.method(0, m + 0x04, color);
            r.method(0, m + 0x08, Float(xy[v][0]));
            r.method(0, m + 0x0C, Float(xy[v][1]));
            r.method(0, m + 0x10, Float(z));
            r.method(0, m + 0x14, Float(reciprocal_w));
            r.method(0, m + 0x18, Float(uv));
            r.method(0, m + 0x1C, Float(uv));
        }
    }

    void DrawD3DTriangle(Rig &r, uint8_t fog = 0, uint32_t fog_color = 0)
    {
        SetupD3DTriangle(r, fog_color);
        DrawD3DVertices(r, fog, 0);
    }

    TEST(NV3Pgraph, TimedTriangleUsesItsPixelWork)
    {
        Rig r(false, 4u << 20, Gfx3D::RendererFactoryFor(Gfx3D::Backend::Software), true);
        DrawD3DTriangle(r);
        EXPECT_EQ(3920u, r.host.scheduled); // 28 x 28 right triangle at one pixel per 100 MHz cycle
        EXPECT_EQ(PGRAPH_STATUS_BUSY, r.rd(PGRAPH_BASE + PGRAPH_STATUS));
        r.host.now = 3920;
        EXPECT_EQ(0u, r.rd(PGRAPH_BASE + PGRAPH_STATUS));
        EXPECT_EQ(0u, r.host.scheduled);
    }

    TEST(NV3Pgraph, D3DTriangleIsDrawnThroughGfx3D)
    {
        Rig r;
        DrawD3DTriangle(r);
        EXPECT_EQ(0u, r.rd(PGRAPH_BASE + PGRAPH_INTR));
        EXPECT_EQ(0x7C00u, r.px16(6, 6)) << "red, modulated by the white texel";
        EXPECT_EQ(0u, r.px16(25, 25)) << "outside the hypotenuse";
    }

    TEST(NV3Pgraph, D3DFogByteMeasuresAmountOfFogColour)
    {
        // NV3DD32 sends a zero fog byte for the DxDiag cube.
        Rig clear;
        DrawD3DTriangle(clear, 0, 0x00ff00);
        EXPECT_EQ(0x7c00u, clear.px16(6, 6));
        Rig fogged;
        DrawD3DTriangle(fogged, 0xff, 0x00ff00);
        EXPECT_EQ(0x03e0u, fogged.px16(6, 6));
    }

    TEST(NV3Pgraph, D3DTexturesInterleaveUAndVAddressBits)
    {
        Rig r;
        SetupD3DTriangle(r, 0);
        r.method(0, 0x308, 0x22000000u); /* one 4x4 ARGB1555 level */
        r.method(0, 0x314, 0x04081001u); /* ZOH_MS */
        /* (1,1) is texel 3 in Morton order and texel 5 in row-major order. */
        r.vram[0x100006] = r.vram[0x100007] = 0xff;
        r.vram[0x10000b] = 0x80; /* opaque black at the linear address */
        DrawD3DVertices(r, 0, 0.375f);
        EXPECT_EQ(0x7c00u, r.px16(6, 6));
    }

    TEST(NV3Pgraph, StagedTextureReadsOnlyItsDmaPages)
    {
        struct TextureTrace {
            std::vector<std::pair<uint32_t, uint32_t>> ranges;
            std::vector<uint8_t> texture;
            unsigned full_syncs = 0;
        } trace;
        class TextureRenderer : public Gfx3D::Renderer {
        public:
            explicit TextureRenderer(TextureTrace &trace) : trace_(trace) {}
            void drawTriangle(const Gfx3D::State &state, const Gfx3D::Vertex &, const Gfx3D::Vertex &,
                              const Gfx3D::Vertex &, float) override
            {
                if (const auto *memory = state.texture.memory)
                    trace_.texture.assign(memory->base, memory->base + memory->size);
            }
            void synchronize() override { ++trace_.full_syncs; }
            bool synchronize(uint32_t offset, uint32_t size) override
            {
                trace_.ranges.emplace_back(offset, size);
                return true;
            }
            bool deferred() const override { return true; }

        private:
            TextureTrace &trace_;
        };

        Rig r(false, 4u << 20, [&](const Gfx3D::Memory &) {
            return std::make_unique<TextureRenderer>(trace);
        });
        SetupD3DTriangle(r, 0);
        r.method(0, 0x308, 0x11000000u); /* 2x2, eight bytes */
        r.ramin(0x3600, 0x00010002u);   /* two-byte DMA adjustment */
        r.ramin(0x3604, 0x1001u);       /* final two texture bytes are beyond the limit */
        r.ramin(0x3608, 0x100003u);
        r.ramin(0x360c, 0x180003u);
        r.method(0, 0x304, 0xffcu);
        r.vram[0x100ffe] = 0x11;
        r.vram[0x100fff] = 0x22;
        r.vram[0x180000] = 0x33;
        r.vram[0x180001] = 0x44;
        r.vram[0x180002] = 0x55;
        r.vram[0x180003] = 0x66;

        const unsigned initial_syncs = trace.full_syncs;
        DrawD3DVertices(r, 0, 0);
        EXPECT_EQ(initial_syncs, trace.full_syncs);
        EXPECT_EQ((std::vector<std::pair<uint32_t, uint32_t>>{{0x100ffe, 2}, {0x180000, 4}}), trace.ranges);
        EXPECT_EQ((std::vector<uint8_t>{0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0, 0}), trace.texture);
        EXPECT_NE(0u, r.rd(PGRAPH_BASE + PGRAPH_DMA_INTR) & (1u << 12));

        trace.ranges.clear();
        trace.texture.clear();
        r.wr(PGRAPH_BASE + PGRAPH_DMA_INTR, 1u << 12);
        r.ramin(0x3600, 0x00010000u);
        r.ramin(0x3604, 3u);
        r.method(0, 0x304, 0);
        for (uint32_t i = 0; i < 8; i++)
            r.vram[0x100000 + i] = uint8_t(i + 1);
        DrawD3DVertices(r, 0, 0);
        // A physically contiguous texture still cannot read past its descriptor's limit.
        EXPECT_EQ((std::vector<std::pair<uint32_t, uint32_t>>{{0x100000, 4}}), trace.ranges);
        EXPECT_EQ((std::vector<uint8_t>{1, 2, 3, 4, 0, 0, 0, 0}), trace.texture);
        EXPECT_NE(0u, r.rd(PGRAPH_BASE + PGRAPH_DMA_INTR) & (1u << 12));
    }

    TEST(NV3Pgraph, D3DFilterUsesTheNv3TexelOrigin)
    {
        Rig nearest;
        SetupD3DTriangle(nearest, 0);
        nearest.method(0, 0x308, 0x22000000u);
        nearest.vram[0x100018] = nearest.vram[0x100019] = 0xff; /* Morton (2,2) */
        DrawD3DVertices(nearest, 0, 0.375f);
        EXPECT_EQ(0x7c00u, nearest.px16(6, 6));

        Rig linear;
        SetupD3DTriangle(linear, 0);
        linear.method(0, 0x308, 0x22000000u);
        linear.method(0, 0x314, 0x04081002u); /* FOH */
        linear.vram[0x100006] = linear.vram[0x100007] = 0xff; /* Morton (1,1) */
        DrawD3DVertices(linear, 0, 0.25f);
        EXPECT_EQ(0x7c00u, linear.px16(6, 6));
    }

    TEST(NV3Pgraph, D3DTextureCoordinatesAreWeightedOnce)
    {
        Rig r;
        SetupD3DTriangle(r, 0);
        r.method(0, 0x308, 0x22000000u);
        r.method(0, 0x314, 0x04081001u); /* ZOH_MS */
        r.vram[0x100000] = 0;
        r.vram[0x100001] = 0x80; /* opaque black at the origin */
        r.vram[0x100006] = r.vram[0x100007] = 0xff; /* Morton (1,1) */
        DrawD3DVertices(r, 0, 0.375f, 0xffff0000u, 0.5f, 1.0f / 65536.0f);
        EXPECT_EQ(0x7c00u, r.px16(6, 6));
    }

    TEST(NV3Pgraph, D3DMultipliesTextureAndVertexAlpha)
    {
        Rig r;
        SetupD3DTriangle(r, 0);
        r.method(0, 0x314, 0x04081100u); /* A8R8G8B8 vertex color */
        DrawD3DVertices(r, 0, 0, 0x00ff0000u);
        EXPECT_EQ(0u, r.px16(6, 6)) << "an opaque texture must retain the vertex fade";
    }

    TEST(NV3Pgraph, D3DXrgbVertexIgnoresUnusedAlphaByte)
    {
        Rig r;
        SetupD3DTriangle(r, 0);
        DrawD3DVertices(r, 0, 0, 0x00ff0000u);
        EXPECT_EQ(0x7c00u, r.px16(6, 6));
    }

    TEST(NV3Pgraph, D3DSourceAlphaOneChangesBlendAfterTheAlphaTest)
    {
        Rig r;
        SetupD3DTriangle(r, 0);
        r.method(0, 0x314, 0x04081d00u);
        r.method(0, 0x318, 0x500); /* greater than zero */
        DrawD3DVertices(r, 0, 0, 0x00ff0000u);
        EXPECT_EQ(0u, r.px16(6, 6));
        r.method(0, 0x318, 0x800); /* always */
        DrawD3DVertices(r, 0, 0, 0x00ff0000u);
        EXPECT_EQ(0x7c00u, r.px16(6, 6));
    }

    TEST(NV3Pgraph, D3DScreenDepthLetsNearerTrianglesPassLessThan)
    {
        Rig r;
        SetupD3DTriangle(r, 0, true);
        r.wr(PGRAPH_BASE + PGRAPH_SURF_OFFSET + 12, 0x200000);
        ASSERT_EQ(0x200000u, r.rd(PGRAPH_BASE + PGRAPH_SURF_OFFSET + 12));
        memset(r.vram.data() + 0x200000, 0xff, PITCH * 32);
        r.method(0, 0x314, 0x03321000u); /* color and zeta write on less-than */
        DrawD3DVertices(r, 0, 0, 0xffff0000u, 0.75f);
        ASSERT_EQ(0x7c00u, r.px16(6, 6));
        DrawD3DVertices(r, 0, 0, 0xff00ff00u, 0.25f);
        EXPECT_EQ(0x03e0u, r.px16(6, 6));
        DrawD3DVertices(r, 0, 0, 0xff0000ffu, 0.5f);
        EXPECT_EQ(0x03e0u, r.px16(6, 6));
    }

    TEST(NV3Pgraph, DeferredD3DDrawingIsReportedToTheHost)
    {
        Rig r(false, 4u << 20, Gfx3D::DeferringRenderers());
        DrawD3DTriangle(r);
        EXPECT_EQ(0u, r.px16(6, 6));
        EXPECT_GT(r.host.deferrals, 0u) << "the CPU would read video memory without the triangle";
        r.card.pgraph().flush3D();
        EXPECT_EQ(0x7C00u, r.px16(6, 6));
    }

    TEST(NV3Pgraph, VblankReadsOnlyTheDisplayedSurface)
    {
        class ScanoutRenderer : public Gfx3D::DeferringRenderer {
        public:
            using Gfx3D::DeferringRenderer::DeferringRenderer;
            using Gfx3D::DeferringRenderer::synchronize;

            bool synchronize(uint32_t offset, uint32_t size) override
            {
                const uint32_t pixel = 6 * PITCH + 6 * 2;
                if (offset <= pixel && pixel - offset < size)
                    Gfx3D::DeferringRenderer::synchronize();
                return deferred();
            }
        };
        Rig r(false, 4u << 20, [](const Gfx3D::Memory &memory) {
            return std::make_unique<ScanoutRenderer>(memory);
        });
        DrawD3DTriangle(r);

        r.card.vblank(0x200000, 0x10000);
        EXPECT_EQ(0u, r.px16(6, 6));
        EXPECT_NE(0u, r.rd(PGRAPH_BASE + PGRAPH_INTR) & PGRAPH_INTR_VBLANK);

        r.card.vblank(0, 0x10000);
        EXPECT_EQ(0x7c00u, r.px16(6, 6));
    }

    TEST(NV3Pgraph, Rgb555BlitRetainsUnrelatedDeferredDrawing)
    {
        class BlitRenderer : public Gfx3D::DeferringRenderer {
        public:
            using Gfx3D::DeferringRenderer::DeferringRenderer;
            using Gfx3D::DeferringRenderer::synchronize;
            bool synchronize(uint32_t offset, uint32_t size) override
            {
                const uint32_t drawing = 6 * PITCH + 12;
                if (offset <= drawing && drawing - offset < size)
                    Gfx3D::DeferringRenderer::synchronize();
                return deferred();
            }
        };

        Rig r(false, 4u << 20, [](const Gfx3D::Memory &memory) {
            return std::make_unique<BlitRenderer>(memory);
        });
        DrawD3DTriangle(r);
        r.wr(PGRAPH_BASE + PGRAPH_SURF_OFFSET + 4, 0x200000);
        r.wr(PGRAPH_BASE + PGRAPH_SURF_OFFSET + 8, 0x300000);
        r.card.vram().write16(0x200000, 0x83e0u);
        r.object(H_BLIT, CLASS_BLIT, 0x345, 0x17410000u);
        r.method(1, 0, H_BLIT);
        r.method(1, 0x300, 0);
        r.method(1, 0x304, 0);
        r.method(1, 0x308, 1u << 16 | 1u);

        EXPECT_EQ(0x03e0u, r.card.vram().read16(0x300000));
        EXPECT_EQ(0u, r.px16(6, 6));
        EXPECT_EQ(0x7c00u, r.card.bar1Read(6 * PITCH + 12, 2));
    }

    TEST(NV3Pgraph, SystemNotifierDoesNotReadBackPendingDrawing)
    {
        Rig r(false, 4u << 20, Gfx3D::DeferringRenderers());
        DrawD3DTriangle(r);
        r.ramin(0x3800, 0x02010000u);
        r.ramin(0x3804, 0xfffu);
        r.ramin(0x3808, 0x4003u);
        r.object(0x80000031u, CLASS_RECT, 0x356, 0x17100003u, 0x380u << 16);
        memset(&r.host.system[0x4000], 0xff, 16);
        r.host.now = 5000000;

        r.method(1, 0, 0x80000031u);
        r.method(1, 0x104, 1);
        r.method(1, 0x304, 0x11);

        EXPECT_EQ(0, r.host.system[0x400f]);
        EXPECT_NE(0u, r.rd(PGRAPH_BASE + PGRAPH_INTR) & PGRAPH_INTR_NOTIFY);
        EXPECT_EQ(0u, r.px16(6, 6));
        EXPECT_EQ(0x7c00u, r.card.bar1Read(6 * PITCH + 12, 2));
    }

    TEST(NV3Pgraph, RasterStateUpdatesLeaveTrianglesOnTheRenderer)
    {
        Rig r(false, 4u << 20, Gfx3D::DeferringRenderers());
        DrawD3DTriangle(r);
        r.method(1, 0, H_ROP);
        r.method(1, 0x300, 0xcc);
        r.method(2, 0, H_CLIP);
        r.method(2, 0x300, 0);
        EXPECT_EQ(0u, r.px16(6, 6));
        const uint32_t pixel = 6 * PITCH + 6 * 2;
        EXPECT_EQ(0x7c00u, r.card.bar1Read(pixel, 2));
    }

    TEST(NV3Pgraph, SystemDmaReadLeavesTrianglesOnTheRenderer)
    {
        Rig r(false, 4u << 20, Gfx3D::DeferringRenderers());
        DrawD3DTriangle(r);
        r.ramin(0x4700, 0x02010000);
        r.ramin(0x4704, 0xfff);
        r.ramin(0x4708, 0x4003);
        r.host.system[0x4000] = 0x7e;
        const auto dma = r.card.pgraph().dmaObject(0x470);
        EXPECT_EQ(0x7e, r.card.pgraph().dmaRead8(dma, 0));
        EXPECT_EQ(0u, r.px16(6, 6));
        EXPECT_EQ(0x7c00u, r.card.bar1Read(6 * PITCH + 6 * 2, 2));
    }

    TEST(NV3Pgraph, SolidFillsDoNotReadBackAnUnrelatedTriangle)
    {
        class FillRenderer : public Gfx3D::DeferringRenderer {
        public:
            explicit FillRenderer(const Gfx3D::Memory &memory)
                : Gfx3D::DeferringRenderer(memory), memory_(memory)
            {
            }
            bool fill(const Gfx3D::Fill &fill) override
            {
                EXPECT_EQ(0x200000u, fill.offset);
                Gfx3D::FillMemory(memory_, fill);
                return true;
            }
        private:
            Gfx3D::Memory memory_;
        };
        struct FillCase {
            uint32_t gpu_class, context, color_method;
        };
        const FillCase cases[] = {
            { CLASS_GDI, 0x17200000u, 0x3fcu },
            { CLASS_GDI, 0x10202100u, 0x3fcu },
            { CLASS_RECT, 0x17200000u, 0x304u }
        };
        for (const FillCase &fill_case : cases) {
            SCOPED_TRACE(fill_case.context);
            SCOPED_TRACE(fill_case.gpu_class);
            Rig r(false, 4u << 20, [](const Gfx3D::Memory &memory) {
                return std::make_unique<FillRenderer>(memory);
            });
            DrawD3DTriangle(r);
            r.wr(PGRAPH_BASE + PGRAPH_SURF_OFFSET + 4, 0x200000);
            r.wr(PGRAPH_BASE + PGRAPH_ROP, 0xcc);
            r.wr(PGRAPH_BASE + PGRAPH_PATT_MONO_A0, 0xff);
            r.wr(PGRAPH_BASE + PGRAPH_PATT_MONO_A1, 0xff);
            r.object(0x951u, fill_case.gpu_class, 0x510, fill_case.context);
            r.method(1, 0, 0x951u);
            r.method(1, fill_case.color_method, 0x83e0u);
            Rect(r, 1, 0, 0, 4, 4);
            EXPECT_EQ(0x03e0u, r.card.vram().read16(0x200000));
            EXPECT_EQ(0u, r.px16(6, 6));
            EXPECT_EQ(0x7c00u, r.card.bar1Read(6 * PITCH + 6 * 2, 2));
        }
    }

    TEST(NV3Pgraph, Windows337M2mfReadbackCompletesBufferNotifier)
    {
        Rig r(false, 4u << 20, Gfx3D::RendererFactoryFor(Gfx3D::Backend::Software), true);
        r.wr(PRAMDAC_BASE + PRAMDAC_MPLL, 0x0101); // 14.318 MHz, one 16-byte transfer in 70 ns
        r.driverInit();
        const uint32_t handle = 0x1020;
        r.object(handle, CLASS_M2MF, 0x500, 0x17000003, (0x475u << 16) | 0x472);
        r.ramin((0x500u << 4) + 8, 0x10475);
        r.ramin(0x4720, 0x02010020);
        r.ramin(0x4724, 0x7fdf);
        r.ramin(0x4728, 0x4003);
        r.ramin(0x4750, 0x02010000);
        r.ramin(0x4754, 0x1f);
        r.ramin(0x4758, 0x4003);
        r.vram[0x6414]        = 0x5a;
        r.vram[0x6415]        = 0xa5;
        r.host.system[0x400f] = 0xff;
        r.method(7, 0, handle);
        r.method(7, 0x30c, 0x6414);
        r.method(7, 0x310, 0x14);
        r.method(7, 0x314, 0x500);
        r.method(7, 0x318, 0);
        r.method(7, 0x31c, 2);
        r.method(7, 0x320, 1);
        r.method(7, 0x324, 0x101);
        r.method(7, 0x328, 0);
        EXPECT_EQ(0x5a, r.host.system[0x4034]);
        EXPECT_EQ(0xa5, r.host.system[0x4035]);
        EXPECT_EQ(PGRAPH_STATUS_BUSY | PGRAPH_STATUS_M2MF | PGRAPH_STATUS_DMA | PGRAPH_STATUS_NOTIFY,
                  r.rd(PGRAPH_BASE + PGRAPH_STATUS));
        EXPECT_EQ(70u, r.host.scheduled);
        EXPECT_EQ(0xff, r.host.system[0x400f]);
        r.host.now = 69;
        r.card.timerEvent();
        EXPECT_EQ(0xff, r.host.system[0x400f]);
        r.host.now++;
        r.card.timerEvent();
        EXPECT_EQ(0, r.host.system[0x400f]);
        EXPECT_EQ(0u, r.rd(PGRAPH_BASE + PGRAPH_DMA_INTR));

        r.card.pgraph().setScanoutBandwidth(16000000);
        r.host.system[0x400f] = 0xff;
        r.method(7, 0x328, 1);
        EXPECT_EQ(76u, r.host.scheduled);
        EXPECT_EQ(0u, r.rd(PGRAPH_BASE + PGRAPH_INTR) & PGRAPH_INTR_NOTIFY);
        r.host.now += 76;
        r.card.timerEvent();
        EXPECT_EQ(0, r.host.system[0x400f]);
        EXPECT_NE(0u, r.rd(PGRAPH_BASE + PGRAPH_INTR) & PGRAPH_INTR_NOTIFY);
    }

    TEST(NV3Pgraph, M2mfUploadUsesEachPitchAndIncrementAndSignalsBufferContext)
    {
        Rig r;
        r.driverInit();
        const uint32_t handle = 0x1020;
        r.object(handle, CLASS_M2MF, 0x500, 0x17000003, (0x476u << 16) | 0x472);
        r.ramin(0x5008, 0x475); /* upload from main DMA to linear VRAM */
        r.ramin(0x4720, 0x02010000);
        r.ramin(0x4724, 0x10a); /* inclusive: second byte on the second line */
        r.ramin(0x4728, 0x4003);
        r.ramin(0x4750, 0x02010000);
        r.ramin(0x4754, 0x1f);
        r.ramin(0x4758, 0x5003);
        r.ramin(0x4760, 0x02010000);
        r.ramin(0x4764, 0x1f);
        r.ramin(0x4768, 0x6003);
        r.host.system[0x4100] = 0x11;
        r.host.system[0x4102] = 0x22;
        r.host.system[0x4108] = 0x33;
        r.host.system[0x410a] = 0x44;
        r.host.system[0x500f] = r.host.system[0x501f] = r.host.system[0x600f] = 0xff;

        r.method(7, 0, handle);
        r.method(7, 0x30c, 0x100);
        r.method(7, 0x310, 0x200);
        r.method(7, 0x314, 8);
        r.method(7, 0x318, 16);
        r.method(7, 0x31c, 2);
        r.method(7, 0x320, 2);
        r.method(7, 0x324, 0x402);
        r.method(7, 0x328, 0);

        EXPECT_EQ(0x11, r.vram[0x200]);
        EXPECT_EQ(0x22, r.vram[0x204]);
        EXPECT_EQ(0x33, r.vram[0x210]);
        EXPECT_EQ(0x44, r.vram[0x214]);
        EXPECT_EQ(0, r.vram[0x201]);
        EXPECT_EQ(0, r.host.system[0x500f]);
        EXPECT_EQ(0xff, r.host.system[0x501f]);
        EXPECT_EQ(0xff, r.host.system[0x600f]);
        EXPECT_EQ(0u, r.rd(PGRAPH_BASE + PGRAPH_DMA_INTR));
    }

    TEST(NV3Pgraph, M2mfLimitFaultDoesNotCompleteNotification)
    {
        Rig r;
        r.driverInit();
        const uint32_t handle = 0x1020;
        r.object(handle, CLASS_M2MF, 0x500, 0x17000003, (0x475u << 16) | 0x472);
        r.ramin((0x500u << 4) + 8, 0x10475);
        r.ramin(0x4720, 0x02010020);
        r.ramin(0x4724, 0x14);
        r.ramin(0x4728, 0x4003);
        r.ramin(0x4750, 0x02010000);
        r.ramin(0x4754, 0x1f);
        r.ramin(0x4758, 0x4003);
        r.vram[0x6414]        = 0x5a;
        r.vram[0x6415]        = 0xa5;
        r.host.system[0x400f] = 0xff;
        r.method(7, 0, handle);
        r.method(7, 0x30c, 0x6414);
        r.method(7, 0x310, 0x14);
        r.method(7, 0x314, 0x500);
        r.method(7, 0x318, 0);
        r.method(7, 0x31c, 2);
        r.method(7, 0x320, 1);
        r.method(7, 0x324, 0x101);
        r.method(7, 0x328, 0);
        EXPECT_EQ(0, r.host.system[0x4034]);
        EXPECT_EQ(0, r.host.system[0x4035]);
        EXPECT_EQ(0xff, r.host.system[0x400f]);
        EXPECT_EQ(1u << 12, r.rd(PGRAPH_BASE + PGRAPH_DMA_INTR));
    }

    TEST(NV3Pgraph, InvalidChannelContextTrapsBeforeConsumingMethod)
    {
        Rig r;
        r.driverInit();
        r.wr(PGRAPH_BASE + PGRAPH_CTX_CONTROL, 0x10000000);
        r.method(0, 0, H_RECT);
        EXPECT_NE(0u, r.rd(PGRAPH_BASE + PGRAPH_INTR) & PGRAPH_INTR_CTX_SWITCH);
        EXPECT_EQ(0x78u, r.freeCount());
        EXPECT_EQ(CLASS_RECT << 16, r.rd(PGRAPH_BASE + PGRAPH_TRAPPED_ADDR));
        EXPECT_EQ(H_RECT, r.rd(PGRAPH_BASE + PGRAPH_TRAPPED_DATA));
        EXPECT_EQ(0x350u, r.rd(PGRAPH_BASE + PGRAPH_TRAPPED_INST));
        r.wr(PGRAPH_BASE + PGRAPH_CTX_CONTROL, 0x10010000);
        r.wr(PGRAPH_BASE + PGRAPH_INTR, PGRAPH_INTR_CTX_SWITCH);
        r.wr(PGRAPH_BASE + PGRAPH_FIFO, 1);
        EXPECT_EQ(0x7cu, r.freeCount());
        EXPECT_EQ(0u, r.rd(PGRAPH_BASE + PGRAPH_INTR));
    }

    TEST(NV3Pgraph, ChannelSwitchPreservesQueuedMethodAndReportsItsAddress)
    {
        Rig r;
        r.driverInit();
        constexpr unsigned subchannel = 3;
        constexpr uint32_t method     = 0x304;
        constexpr uint32_t data       = 0x10;
        r.method(subchannel, 0, H_RECT);
        r.wr(PGRAPH_BASE + PGRAPH_CTX_USER, 2u << 24);
        r.method(subchannel, method, data);
        EXPECT_NE(0u, r.rd(PGRAPH_BASE + PGRAPH_INTR) & PGRAPH_INTR_CTX_SWITCH);
        EXPECT_EQ(method | (subchannel << 13) | (CLASS_RECT << 16), r.rd(PGRAPH_BASE + PGRAPH_TRAPPED_ADDR));
        EXPECT_EQ(data, r.rd(PGRAPH_BASE + PGRAPH_TRAPPED_DATA));
        EXPECT_EQ(0x350u, r.rd(PGRAPH_BASE + PGRAPH_TRAPPED_INST));
        EXPECT_EQ(0x78u, r.freeCount());

        r.wr(PGRAPH_BASE + PGRAPH_CTX_USER, (CLASS_RECT << 16) | (subchannel << 13));
        r.wr(PGRAPH_BASE + PGRAPH_INTR, PGRAPH_INTR_CTX_SWITCH);
        r.wr(PGRAPH_BASE + PGRAPH_FIFO, 1);
        EXPECT_EQ(0x7cu, r.freeCount());
        EXPECT_EQ(0u, r.rd(PGRAPH_BASE + PGRAPH_INTR));
        Rect(r, subchannel, 2, 1, 1, 1);
        EXPECT_EQ(data, r.px8(2, 1));
    }

} // namespace
} // namespace Nv3Test
