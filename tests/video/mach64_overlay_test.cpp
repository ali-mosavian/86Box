/* Regressions for the Mach64 overlay. Without it, Windows Media Player's video window stayed the graphics behind
   it: DirectDraw put the YUY2 frames in video memory and the scaler registers went unread. Expected pixels are
   worked by hand from the PRG-215R3 8.4.5 equations at 9300K. */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <vector>

#include "../../src/video/mach64/mach64_overlay.h"
#include "../../src/video/mach64/mach64_regs.h"

using namespace Mach64;

namespace {

const uint32_t kBuffer = 0x1000;
const unsigned kWidth  = 8;   /* screen pixels */
const uint32_t kDesk   = 0x008080u;

/* Media Player's registers for a 4x2 YUY2 frame shown 1:1 at x 2-5, y 1-2. */
struct MediaPlayer {
    std::vector<uint8_t> vram = std::vector<uint8_t>(64 * 1024, 0);
    Overlay              o;
    Display              d;

    MediaPlayer()
    {
        const uint8_t lines[2][8] = {
            { 128, 128, 64, 128, 192, 0, 240, 160 }, /* Y0 U Y1 V: chroma 128,128 then 0,160 */
            { 16, 128, 16, 128, 16, 128, 16, 128 },
        };
        for (unsigned y = 0; y < 2; y++)
            for (unsigned i = 0; i < 8; i++)
                vram[kBuffer + y * 8 + i] = lines[y][i];

        d.extended = true;
        d.bpp      = 16;
        d.pitch    = kWidth * 2;
        o.reset();
        o.write(OVERLAY_Y_X_START, (2u << 16) | 1u, ~0u);
        o.write(OVERLAY_Y_X_END, (5u << 16) | 2u, ~0u);
        o.write(OVERLAY_KEY_CNTL, 0x08000211u, ~0u); /* both keys true, always video */
        o.write(OVERLAY_SCALE_INC, 0x10001000u, ~0u);
        o.write(SCALER_HEIGHT_WIDTH, (4u << 16) | 2u, ~0u);
        o.write(SCALER_BUF_PITCH, 4, ~0u);
        o.write(VIDEO_FORMAT, 0x000B000Bu, ~0u);
        o.write(SCALER_BUF0_OFFSET, kBuffer, ~0u);
        o.write(SCALER_BUF1_OFFSET, kBuffer, ~0u);
        o.write(OVERLAY_SCALE_CNTL, 0xC0000002u, ~0u);
    }

    std::vector<uint32_t> row(unsigned int y) const
    {
        std::vector<uint32_t> line(kWidth, kDesk);

        DrawOverlayLine(o.frame(0), d, vram.data(), (uint32_t) vram.size() - 1, line.data(), y, kWidth);
        return line;
    }
};

void
test_media_player_video_shows_in_its_window(void)
{
    MediaPlayer m;

    m.o.verticalSync();
    /* Odd pixels take the mean of the chroma either side; the last pair repeats; red and green clamp at 255. */
    const std::vector<uint32_t> first = { kDesk, kDesk, 0x7E7E7Eu, 0x4F4200u, 0xF8DE00u, 0xFFFF00u, kDesk, kDesk };
    assert(m.row(1) == first);
    /* Y 16 with neutral chroma: 18 + 200 - 218 = 0 red, 18 - 104 - 50 + 136 = 0 green, 18 + 256 - 274 = 0 blue. */
    const std::vector<uint32_t> second = { kDesk, kDesk, 0, 0, 0, 0, kDesk, kDesk };
    assert(m.row(2) == second);
    assert(m.row(0) == std::vector<uint32_t>(kWidth, kDesk));
    assert(m.row(3) == std::vector<uint32_t>(kWidth, kDesk));
}

void
test_window_waits_for_vertical_sync(void)
{
    MediaPlayer m;

    assert(m.row(1)[2] == kDesk); /* nothing latched yet */
    m.o.verticalSync();
    m.o.write(OVERLAY_Y_X_START, (4u << 16) | 1u | OVERLAY_Y_X_LOCK, ~0u);
    m.o.verticalSync();
    assert(m.row(1)[2] == 0x7E7E7Eu); /* locked: still the old window */
    m.o.write(OVERLAY_Y_X_START, (4u << 16) | 1u, ~0u);
    m.o.verticalSync();
    assert(m.row(1)[2] == kDesk && m.row(1)[4] == 0x7E7E7Eu);
}

void
test_graphics_colour_key_picks_where_video_shows(void)
{
    MediaPlayer m;
    const uint16_t key = 0x001F;

    m.vram[2 * 3]     = key & 0xFF; /* graphics row 1 at 0: only pixel 3 is the key */
    m.vram[2 * 3 + 1] = key >> 8;
    for (unsigned i = 0; i < kWidth * 2; i++)
        m.vram[kWidth * 2 + i] = m.vram[i];
    m.d.start = 0;
    m.o.write(OVERLAY_KEY_CNTL, 0x00000050u, ~0u); /* graphics equal to the key; mix GR */
    m.o.write(OVERLAY_GRAPHICS_KEY_CLR, key, ~0u);
    m.o.write(OVERLAY_GRAPHICS_KEY_MSK, 0xFFFF, ~0u);
    m.o.verticalSync();

    const std::vector<uint32_t> keyed = { kDesk, kDesk, kDesk, 0x4F4200u, kDesk, kDesk, kDesk, kDesk };
    assert(m.row(1) == keyed);
}

} // namespace

int
main(void)
{
    test_media_player_video_shows_in_its_window();
    test_window_waits_for_vertical_sync();
    test_graphics_colour_key_picks_where_video_shows();
    printf("all checks passed\n");
    return 0;
}
