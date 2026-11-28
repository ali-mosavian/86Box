/* Regressions for the Mach64 card's registers and display description. In 4 and 8 bpp the cursor took its
   colours from the palette through CUR_CLRn_8, which on a chip with an integrated DAC only drives the feature
   connector: the 256-colour desktop cursor showed whatever the palette held there. */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <vector>

#include "../../src/video/mach64/mach64_card.h"
#include "../../src/video/mach64/mach64_crtc.h"

using namespace Mach64;

namespace {

/* The VGA core and bus as a card sees them: idle, with a palette the test fills. */
struct Host : CardHost {
    uint32_t pal[256] = {};

    unsigned int scanline() override { return 0; }
    bool         verticalBlanking() override { return false; }
    uint8_t      readDac(unsigned int) override { return 0; }
    void         writeDac(unsigned int, uint8_t) override { }
    bool         dac8Bit() override { return false; }
    void         setDac8Bit(bool) override { }
    uint32_t     displayOffPitch(uint32_t written) override { return written; }
    void         registerWritten(unsigned int) override { }
    void         setInterrupt(bool) override { }
    const uint32_t *palette() override { return pal; }
    void         drawingDeferred() override { }
    void         finishFrame() override { }
    bool         busMasterEnabled() override { return false; }
    uint32_t     readSystem(uint32_t) override { return 0; }
    void         writeSystem(uint32_t, uint32_t) override { }
};

struct Board {
    Host                 host;
    std::vector<uint8_t> vram = std::vector<uint8_t>(1 << 20, 0);
    Card                 card;

    explicit Board(Model model)
        : card(model, host)
    {
        card.reset(vram.data(), (uint32_t) vram.size());
    }
};

/* 8 bpp, cursor colour 0 red with index 5, colour 1 green with index 6. */
Cursor
CursorAt8Bpp(Board &b)
{
    b.host.pal[5] = 0xFF123456u;
    b.host.pal[6] = 0xFF654321u;
    b.card.writeRegister(CRTC_GEN_CNTL, CRTC_EXT_DISP_EN | CRTC_EN | (2u << CRTC_PIX_WIDTH_SHIFT));
    b.card.writeRegister(CUR_CLR0, 0xFF000005u);
    b.card.writeRegister(CUR_CLR1, 0x00FF0006u);
    return DescribeCursor(b.card, b.host.pal);
}

void
test_integrated_dac_cursor_is_rgb_at_8bpp(void)
{
    Board        b(Model::RagePro);
    const Cursor c = CursorAt8Bpp(b);

    assert(c.color[0] == 0xFF0000u);
    assert(c.color[1] == 0x00FF00u);
}

void
test_gx_cursor_indexes_the_palette_at_8bpp(void)
{
    Board        b(Model::Mach64GX);
    const Cursor c = CursorAt8Bpp(b);

    assert(c.color[0] == 0x123456u);
    assert(c.color[1] == 0x654321u);
}

} // namespace

int
main(void)
{
    test_integrated_dac_cursor_is_rgb_at_8bpp();
    test_gx_cursor_indexes_the_palette_at_8bpp();
    printf("all checks passed\n");
    return 0;
}
