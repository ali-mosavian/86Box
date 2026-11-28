/* Regressions for the scaler as a blit source (DP_SRC 5, SCALE_3D_FCN 1). Before it, DirectDraw stretches and
   YUY2 blits drew a Gouraud ramp from the colour interpolators the scaler registers alias. Expected pixels are
   worked by hand: the DDAs step 4.12 source pixels per destination pixel, the last pixel and line repeat, and YUV
   converts with ITU-R BT.601 integer coefficients. */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <vector>

#include "../../src/video/mach64/mach64_3d.h"

using namespace Mach64;

namespace {

const uint32_t kSource = 0x8000;
const unsigned kPitch  = 16; /* destination pixels, 32 bpp */
const uint32_t kOpaque = 0xFF000000u;

/* The drawing and 3D engines of a Rage Pro over 64 KB, set up for a scaled blit into a 32 bpp surface at 0. */
struct RagePro {
    std::vector<uint8_t> vram = std::vector<uint8_t>(64 * 1024, 0);
    GuiEngine            gui;
    Engine3D             e3d { gui, []() { return (const uint32_t *) nullptr; } };

    RagePro()
    {
        GuiFeatures f;
        f.ct = f.rage3d = f.vt_b = f.rage_pro = true;
        gui.setMemory(vram.data(), (uint32_t) vram.size());
        gui.setFeatures(f);
        gui.reset();
        e3d.setGeneration(Generation::GTPro);
        e3d.setMemory(vram.data(), (uint32_t) vram.size(), Gfx3D::RendererFactoryFor(Gfx3D::Backend::Software));
        e3d.reset();
        gui.setScaler(&e3d);

        write(DST_OFF_PITCH, (kPitch / 8) << 22);
        write(DST_CNTL, DST_X_DIR | DST_Y_DIR);
        write(DP_SRC, SRC_SCALER_3D << 8);
        write(DP_WRITE_MASK, ~0u);
        write(SC_LEFT_RIGHT, (kPitch - 1) << 16);
        write(SC_TOP_BOTTOM, 15u << 16);
        write(ALPHA_TST_CNTL, 0);
        write(TEX_CNTL, 0);
        write(SCALE_3D_CNTL, SCALE_3D_FCN_SCALE << SCALE_3D_FCN_SHIFT);
        write(SCALE_OFF, kSource);
    }

    void write(unsigned int reg, uint32_t value)
    {
        if (GuiEngine::handles(reg))
            gui.write(reg, value);
        else
            e3d.write(reg, value);
    }

    void source(unsigned format, unsigned pitch, unsigned width, unsigned height, uint32_t x_inc, uint32_t y_inc)
    {
        write(DP_PIX_WIDTH, (format << 28) | PIX_WIDTH_32BPP);
        write(SCALE_PITCH, pitch);
        write(SCALE_WIDTH, width);
        write(SCALE_HEIGHT, height);
        write(SCALE_X_INC, x_inc << 4);
        write(SCALE_Y_INC, y_inc << 4);
        write(SCALE_HACC, 0);
        write(SCALE_VACC, 0);
    }

    void put(uint32_t addr, uint32_t v)
    {
        for (unsigned i = 0; i < 4; i++)
            vram[addr + i] = (uint8_t) (v >> (8 * i));
    }

    /* The blit into (1, 1). */
    void blit(unsigned w, unsigned h)
    {
        write(DST_Y_X, (1u << 16) | 1u);
        write(DST_HEIGHT_WIDTH, (w << 16) | h);
        e3d.synchronize();
    }

    std::vector<uint32_t> row(unsigned y, unsigned w) const
    {
        std::vector<uint32_t> out;
        for (unsigned x = 1; x <= w; x++) {
            const uint8_t *p = &vram[(y * kPitch + x) * 4];
            out.push_back(p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t) p[3] << 24));
        }
        return out;
    }
};

/* 3x2 aRGB8888 with red 20h, 60h, A0h across and blue 40h on the second line; what lies past it shows if read. */
void
put_ramp(RagePro &c, unsigned pitch)
{
    const uint32_t red[3] = { 0x200000u, 0x600000u, 0xA00000u };
    for (unsigned x = 0; x < 3; x++) {
        c.put(kSource + x * 4, red[x]);
        c.put(kSource + (pitch + x) * 4, red[x] | 0x40u);
    }
    c.put(kSource + 3 * 4, 0xFFFFFFu);
    c.put(kSource + (pitch + 3) * 4, 0xFFFFFFu);
    for (unsigned x = 0; x < 4; x++)
        c.put(kSource + (2 * pitch + x) * 4, 0x00FF00u);
}

void
test_stretch_blends_neighbours_and_repeats_the_edge(void)
{
    RagePro c;
    put_ramp(c, 8);
    c.source(6, 8, 3, 2, 0x800, 0x800); /* twice as wide and tall */
    c.blit(6, 4);

    const uint32_t r[6] = { 0x200000u, 0x400000u, 0x600000u, 0x800000u, 0xA00000u, 0xA00000u };
    for (unsigned y = 0; y < 4; y++) {
        const uint32_t blue = y == 0 ? 0 : y == 1 ? 0x20u : 0x40u;
        for (unsigned x = 0; x < 6; x++)
            assert(c.row(1 + y, 6)[x] == (kOpaque | r[x] | blue));
    }
}

void
test_replicate_picks_the_pixel_under_the_accumulator(void)
{
    RagePro c;
    put_ramp(c, 8);
    c.source(6, 8, 3, 2, 0x800, 0x800);
    c.write(SCALE_3D_CNTL, (SCALE_3D_FCN_SCALE << SCALE_3D_FCN_SHIFT) | SCALE_PIX_REP);
    c.blit(6, 4);

    const uint32_t r[6] = { 0x200000u, 0x200000u, 0x600000u, 0x600000u, 0xA00000u, 0xA00000u };
    for (unsigned y = 0; y < 4; y++)
        for (unsigned x = 0; x < 6; x++)
            assert(c.row(1 + y, 6)[x] == (kOpaque | r[x] | (y < 2 ? 0 : 0x40u)));
}

/* The Rage Pro's increments have 8 integer bits: a 16:1 shrink. */
void
test_rage_pro_shrinks_by_more_than_fifteen(void)
{
    RagePro c;
    for (unsigned x = 0; x < 48; x++)
        c.put(kSource + x * 4, x << 16);
    c.source(6, 48, 48, 1, 0x10000, 0x1000);
    c.write(SCALE_3D_CNTL, (SCALE_3D_FCN_SCALE << SCALE_3D_FCN_SHIFT) | SCALE_PIX_REP);
    c.blit(3, 1);

    const std::vector<uint32_t> picked = { kOpaque, kOpaque | 0x100000u, kOpaque | 0x200000u };
    assert(c.row(1, 3) == picked);
}

/* VYUY422: bytes Y0 U Y1 V. Odd pixels take the mean of the chroma either side; the last pair repeats. */
void
test_yuy2_converts_to_rgb(void)
{
    RagePro       c;
    const uint8_t yuy2[8] = { 128, 128, 235, 128, 128, 128, 16, 192 };
    for (unsigned i = 0; i < 8; i++)
        c.vram[kSource + i] = yuy2[i];
    c.source(11, 8, 4, 1, 0x1000, 0x1000);
    c.blit(4, 1);

    /* Y 128 neutral: 298 * 112 + 128 >> 8 = 130. V 160 on Y 235: red and blue clamp, green 58734 >> 8 = 229.
       V 192 on Y 128: red 59680 >> 8 = 233, green 20192 >> 8 = 78. V 192 on Y 16: red 26304 >> 8 = 102. */
    const std::vector<uint32_t> rgb = { kOpaque | 0x828282u, kOpaque | 0xFFE5FFu, kOpaque | 0xE94E82u,
                                        kOpaque | 0x660000u };
    assert(c.row(1, 4) == rgb);
}

void
test_apple_yuv_mode_reads_signed_chroma(void)
{
    RagePro       c;
    const uint8_t yuy2[4] = { 128, 0, 128, 0 };
    for (unsigned i = 0; i < 4; i++)
        c.vram[kSource + i] = yuy2[i];
    c.source(11, 8, 2, 1, 0x1000, 0x1000);
    c.write(SCALE_3D_CNTL, (SCALE_3D_FCN_SCALE << SCALE_3D_FCN_SHIFT) | APPLE_YUV_MODE);
    c.blit(2, 1);

    assert(c.row(1, 2) == std::vector<uint32_t>(2, kOpaque | 0x828282u));
}

/* SCALE_VACC counts on through the blit, so a driver must reload it. */
void
test_vertical_accumulator_steps_with_the_blit(void)
{
    RagePro c;
    put_ramp(c, 8);
    c.source(6, 8, 3, 2, 0x800, 0x800);
    c.write(SCALE_VACC, 0x100u << 4);
    c.blit(6, 3);

    assert(c.e3d.read(SCALE_VACC) == ((0x100u + 3 * 0x800u) << 4));
    assert(c.row(1, 1)[0] == (kOpaque | 0x200000u | 0x04u)); /* 1/16 of the way to blue 40h */
}

} // namespace

int
main(void)
{
    test_stretch_blends_neighbours_and_repeats_the_edge();
    test_replicate_picks_the_pixel_under_the_accumulator();
    test_rage_pro_shrinks_by_more_than_fifteen();
    test_yuy2_converts_to_rgb();
    test_apple_yuv_mode_reads_signed_chroma();
    test_vertical_accumulator_steps_with_the_blit();
    printf("all checks passed\n");
    return 0;
}
