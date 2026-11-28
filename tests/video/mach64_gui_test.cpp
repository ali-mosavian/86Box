/* Regressions for how the Mach64 GUI engine fills rectangles and draws lines. Each solid fill once put all
   deferred 3D drawing into video memory first, a whole-surface GPU read back and upload per fill, every frame. A
   fill now goes to the renderer, and memory changes only through it; fills it cannot take keep the old order.
   Lines coloured by the 3D unit (NFS3's map) drew black on the CPU after the same full sync, and ran its races at
   0.69x; they are now shaded by the 3D unit like rectangles and trapezoids. A host-data operation short of its
   data stayed busy through later register writes, where the RRG has it finish, so idle waits hung. */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <utility>
#include <vector>

#include "../../src/video/mach64/mach64_gui.h"

using namespace Mach64;

namespace {

const uint32_t kPitch = 64; /* pixels */

/* The 3D unit as the engine sees it: where operations start and the pixels it is asked to draw. */
struct Scaler : ScalerSource {
    std::vector<std::pair<int, int>> starts, pixels;

    void begin(int x, int y) override { starts.push_back({ x, y }); }
    void span(int y, int x0, int x1) override
    {
        for (int x = x0; x < x1; x++)
            pixels.push_back({ x, y });
    }
};

/* 256 KB of video memory, a 64 pixel wide 8 bpp surface at 0, and a renderer that may take fills. */
struct Gui {
    std::vector<uint8_t>     vram = std::vector<uint8_t>(256 * 1024, 0);
    GuiEngine                e;
    int                      synchronized = 0;
    bool                     take_fills   = true;
    std::vector<Gfx3D::Fill> fills;

    Gui()
    {
        e.setMemory(vram.data(), (uint32_t) vram.size());
        e.setBeforeMemoryAccess([this]() { synchronized++; });
        e.setFill([this](const Gfx3D::Fill &f) {
            if (!take_fills)
                return false;
            fills.push_back(f);
            Gfx3D::FillMemory(Gfx3D::Memory { vram.data(), (uint32_t) vram.size() }, f);
            return true;
        });
        e.reset();
        e.write(DST_OFF_PITCH, (kPitch / 8) << 22);
        e.write(DP_PIX_WIDTH, 0x00020202u);
        e.write(DST_CNTL, DST_X_DIR | DST_Y_DIR);
        e.write(DP_SRC, SRC_FRGD_COLOR << 8);
        e.write(DP_MIX, 0x00070000u); /* foreground: source */
    }

    void fill(int x, int y, unsigned int w, unsigned int h)
    {
        e.write(DST_Y_X, ((uint32_t) x << 16) | ((uint32_t) y & 0x7FFF));
        e.write(DST_HEIGHT_WIDTH, (w << 16) | h);
    }

    std::vector<uint8_t> row(unsigned int y, unsigned int n) const
    {
        return std::vector<uint8_t>(vram.begin() + y * kPitch, vram.begin() + y * kPitch + n);
    }
};

void
test_solid_fill_goes_to_the_renderer(void)
{
    Gui g;
    g.e.write(DP_FRGD_CLR, 0x5A);
    g.e.write(SC_LEFT_RIGHT, (5u << 16) | 2u);
    g.fill(0, 1, 8, 2);

    assert(g.synchronized == 0);
    assert(g.fills.size() == 1);
    const std::vector<uint8_t> clipped = { 0, 0, 0x5A, 0x5A, 0x5A, 0x5A, 0, 0 };
    assert(g.row(0, 8) == std::vector<uint8_t>(8, 0));
    assert(g.row(1, 8) == clipped);
    assert(g.row(2, 8) == clipped);
    assert(g.row(3, 8) == std::vector<uint8_t>(8, 0));
}

void
test_declined_fill_synchronizes_first(void)
{
    Gui g;
    g.take_fills = false;
    g.e.write(DP_FRGD_CLR, 0x77);
    g.fill(1, 0, 3, 2);

    assert(g.synchronized == 1);
    const std::vector<uint8_t> filled = { 0, 0x77, 0x77, 0x77, 0 };
    assert(g.row(0, 5) == filled);
    assert(g.row(1, 5) == filled);
}

void
test_masked_fill_reads_memory_after_synchronizing(void)
{
    Gui g;
    g.e.write(DP_FRGD_CLR, 0xFF);
    g.e.write(DP_WRITE_MASK, 0x0F);
    g.vram[0] = 0x30;
    g.fill(0, 0, 1, 1);

    assert(g.fills.empty());
    assert(g.synchronized == 1);
    assert(g.vram[0] == 0x3F);
}

void
test_line_from_the_3d_unit_is_shaded_by_it(void)
{
    GuiFeatures features;
    features.rage3d = true;
    Gui    g;
    Scaler scaler;
    g.e.setFeatures(features);
    g.e.setScaler(&scaler);
    g.e.write(DP_SRC, SRC_SCALER_3D << 8);
    g.e.write(DST_CNTL, DST_X_DIR | DST_Y_DIR | DST_LAST_PEL);
    g.e.write(DST_Y_X, 0);
    g.e.write(DST_BRES_ERR, 0);                      /* 2dy - dx */
    g.e.write(DST_BRES_INC, 4);                      /* 2dy */
    g.e.write(DST_BRES_DEC, (uint32_t) -4 & 0x3FFFF); /* 2(dy - dx) */
    g.e.write(DST_BRES_LNTH, 5);

    const std::vector<std::pair<int, int>> line = { { 0, 0 }, { 1, 1 }, { 2, 1 }, { 3, 2 }, { 4, 2 } };
    assert(scaler.starts == (std::vector<std::pair<int, int>> { { 0, 0 } }));
    assert(scaler.pixels == line);
    assert(g.synchronized == 0);
    assert(g.row(0, 8) == std::vector<uint8_t>(8, 0));
    assert(g.e.read(DST_Y_X) == ((4u << 16) | 2u)); /* rests on the last pixel */
}

void
test_register_write_ends_a_starved_host_blit(void)
{
    Gui g;
    for (unsigned x = 0; x < 8; x++)
        g.vram[x] = 0xEE;
    g.e.write(DP_SRC, SRC_HOST_DATA << 8);
    g.fill(0, 0, 4, 1);
    g.e.write(HOST_DATA0, 0x2211, 0xFFFF); /* two of the four pixels */
    assert(g.e.read(GUI_STAT) & GUI_ACTIVE);

    g.e.write(DP_FRGD_CLR, 0);
    assert(!(g.e.read(GUI_STAT) & GUI_ACTIVE));
    assert(g.vram[0] == 0x11 && g.vram[1] == 0x22);
    const std::vector<uint8_t> after = g.row(0, 8);
    g.e.write(HOST_DATA0, 0x44332211); /* expected by nothing */
    assert(g.row(0, 8) == after);
}

} // namespace

int
main(void)
{
    test_solid_fill_goes_to_the_renderer();
    test_declined_fill_synchronizes_first();
    test_masked_fill_reads_memory_after_synchronizing();
    test_line_from_the_3d_unit_is_shaded_by_it();
    test_register_write_ends_a_starved_host_blit();
    printf("all checks passed\n");
    return 0;
}
